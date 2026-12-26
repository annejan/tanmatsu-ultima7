// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The engine's files. Exult reads its data in pieces of 1 to 4 bytes with a
// seek before most of them, from files that it opens again and again: with
// std::ifstream a start is 164 MB of reads (measured with strace on the PC,
// SCOUT.md). Here the files that never change, STATIC of the two games and
// Exult's own data folder, go through one cache of 4 KB blocks, and a file
// stays open between two uses. Saved games and the running game (GAMEDAT)
// are read and written without the cache.
//
// files/utils.cc has a place for this: U7set_istream_factory().
// U7ListFiles() at the end takes the place of files/listfiles.cc, which
// needs glob().

#include "u7_files.h"

#include "listfiles.h"
#include "u7_sys.h"
#include "utils.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <istream>
#include <memory>
#include <mutex>
#include <ostream>
#include <set>
#include <streambuf>
#include <string>
#include <vector>

namespace {
	using off = std::streamoff;

	std::mutex    lock;
	U7_file_stats stats;

	// ---- the block cache ----

	constexpr int BLOCK     = 4096;
	constexpr int NBLOCKS   = 256;    // 1 MB
	constexpr int AHEAD     = 4;      // blocks in one read of the card, going forward
	constexpr int NBUCKETS  = 512;
	constexpr int MAX_OPEN  = 8;
	constexpr int NO_BLOCK  = -1;

	struct File {
		std::string path;
		int         fd   = -1;
		off         size = 0;
		unsigned    used = 0;    // clock value of the last read
	};

	std::vector<std::unique_ptr<File>> files;    // the index is the file's number
	int                                num_open = 0;
	unsigned                           clock_now = 0;

	struct Slot {
		int file = -1;
		int block;
		int next;             // in the bucket
		int newer, older;     // in the order of use
	};

	Slot     slots[NBLOCKS];
	int      buckets[NBUCKETS];
	int      newest, oldest;
	uint8_t* memory  = nullptr;
	uint8_t* staging = nullptr;

	int bucket_of(int file, int block) {
		return (static_cast<unsigned>(file) * 131U + static_cast<unsigned>(block)) % NBUCKETS;
	}

	bool cache_init() {
		if (memory) {
			return true;
		}
		memory  = static_cast<uint8_t*>(malloc(static_cast<size_t>(BLOCK) * NBLOCKS));
		staging = static_cast<uint8_t*>(u7_card_buffer(static_cast<size_t>(BLOCK) * AHEAD));
		if (!memory || !staging) {
			return false;
		}
		for (int& b : buckets) {
			b = NO_BLOCK;
		}
		for (int i = 0; i < NBLOCKS; i++) {
			slots[i].newer = i - 1;
			slots[i].older = i + 1 < NBLOCKS ? i + 1 : NO_BLOCK;
		}
		newest = 0;
		oldest = NBLOCKS - 1;
		return true;
	}

	void use(int s) {    // to the front
		Slot& a = slots[s];
		if (newest == s) {
			return;
		}
		slots[a.newer].older = a.older;
		if (a.older != NO_BLOCK) {
			slots[a.older].newer = a.newer;
		} else {
			oldest = a.newer;
		}
		a.newer             = NO_BLOCK;
		a.older             = newest;
		slots[newest].newer = s;
		newest              = s;
	}

	int find(int file, int block) {
		int s = buckets[bucket_of(file, block)];
		while (s != NO_BLOCK && (slots[s].file != file || slots[s].block != block)) {
			s = slots[s].next;
		}
		return s;
	}

	int take(int file, int block) {    // the oldest place, for a new block
		const int s = oldest;
		Slot&     a = slots[s];
		if (a.file >= 0) {
			int* p = &buckets[bucket_of(a.file, a.block)];
			while (*p != s) {
				p = &slots[*p].next;
			}
			*p = a.next;
		}
		a.file  = file;
		a.block = block;
		int& b  = buckets[bucket_of(file, block)];
		a.next  = b;
		b       = s;
		use(s);
		return s;
	}

	bool open_again(File& f) {
		if (f.fd >= 0) {
			return true;
		}
		if (num_open >= MAX_OPEN) {
			File* old = nullptr;
			for (auto& g : files) {
				if (g->fd >= 0 && (!old || g->used < old->used)) {
					old = g.get();
				}
			}
			close(old->fd);
			old->fd = -1;
			num_open--;
		}
		f.fd = open(f.path.c_str(), O_RDONLY);
		stats.opens++;
		if (f.fd < 0) {
			return false;
		}
		num_open++;
		return true;
	}

	// The cached block, read from the card if it is not there. Call it with
	// the lock held.
	const uint8_t* get_block(int number, int block) {
		int s = find(number, block);
		if (s != NO_BLOCK) {
			stats.hits++;
			use(s);
			return memory + static_cast<size_t>(s) * BLOCK;
		}
		File& f = *files[number];
		if (!open_again(f)) {
			return nullptr;
		}
		f.used = ++clock_now;
		// A reader that goes forward gets the next blocks in the same read.
		int count = block > 0 && find(number, block - 1) != NO_BLOCK ? AHEAD : 1;
		const off start = static_cast<off>(block) * BLOCK;
		while (count > 1 && (start + static_cast<off>(count - 1) * BLOCK >= f.size || find(number, block + count - 1) != NO_BLOCK)) {
			count--;
		}
		size_t want = static_cast<size_t>(count) * BLOCK;
		if (start + static_cast<off>(want) > f.size) {
			want = static_cast<size_t>(f.size - start);
		}
		size_t got = 0;
		if (lseek(f.fd, start, SEEK_SET) == start) {
			while (got < want) {
				const auto n = read(f.fd, staging + got, want - got);
				if (n <= 0) {
					break;
				}
				got += n;
			}
		}
		stats.reads++;
		stats.bytes += got;
		if (got < want) {
			u7_log("%s: read %u of %u bytes at %ld (errno %d)", f.path.c_str(), static_cast<unsigned>(got),
				   static_cast<unsigned>(want), static_cast<long>(start), errno);
			return nullptr;
		}
		// The wanted block last, so that it is the newest.
		for (int i = count - 1; i >= 0; i--) {
			s                  = take(number, block + i);
			const size_t from  = static_cast<size_t>(i) * BLOCK;
			const size_t bytes = want - from < BLOCK ? want - from : BLOCK;
			memcpy(memory + static_cast<size_t>(s) * BLOCK, staging + from, bytes);
		}
		return memory + static_cast<size_t>(s) * BLOCK;
	}

	size_t cached_read(int number, off pos, char* to, size_t n) {
		const std::lock_guard<std::mutex> hold(lock);
		const off                         size = files[number]->size;
		size_t                            done = 0;
		while (done < n && pos < size) {
			const int      block = static_cast<int>(pos / BLOCK);
			const int      in    = static_cast<int>(pos % BLOCK);
			const uint8_t* p     = get_block(number, block);
			if (!p) {
				break;
			}
			size_t m = BLOCK - in;
			m        = std::min<size_t>(m, n - done);
			m        = std::min<size_t>(m, static_cast<size_t>(size - pos));
			memcpy(to + done, p + in, m);
			done += m;
			pos += m;
		}
		stats.wanted += done;
		return done;
	}

	// ---- streams ----

	// A stream for reading. The derived class reads at a place in the file.
	class Reader : public std::streambuf {
	public:
		Reader(char* buffer, size_t size) : buf(buffer), bufsize(size) {
			setg(buf, buf, buf);
		}

	protected:
		virtual size_t read_at(off pos, char* to, size_t n) = 0;

		off size = 0;

		int_type underflow() override {
			if (gptr() < egptr()) {
				return traits_type::to_int_type(*gptr());
			}
			const size_t n = read_at(end, buf, bufsize);
			setg(buf, buf, buf + n);
			end += n;
			return n ? traits_type::to_int_type(*buf) : traits_type::eof();
		}

		std::streamsize xsgetn(char* to, std::streamsize n) override {
			std::streamsize done = 0;
			while (done < n) {
				const std::streamsize have = egptr() - gptr();
				if (have > 0) {
					const std::streamsize m = std::min(have, n - done);
					memcpy(to + done, gptr(), m);
					gbump(static_cast<int>(m));
					done += m;
				} else if (n - done >= static_cast<std::streamsize>(bufsize)) {
					const size_t m = read_at(end, to + done, n - done);
					end += m;
					setg(buf, buf, buf);
					done += m;
					if (m == 0) {
						break;
					}
				} else if (traits_type::eq_int_type(underflow(), traits_type::eof())) {
					break;
				}
			}
			return done;
		}

		pos_type seekoff(off_type o, std::ios_base::seekdir dir, std::ios_base::openmode) override {
			off to = o;
			if (dir == std::ios_base::cur) {
				to += end - (egptr() - gptr());
			} else if (dir == std::ios_base::end) {
				to += size;
			}
			return go(to);
		}

		pos_type seekpos(pos_type p, std::ios_base::openmode) override {
			return go(off(p));
		}

	private:
		pos_type go(off to) {
			if (to < 0) {
				return pos_type(off_type(-1));
			}
			const off first = end - (egptr() - eback());
			if (to >= first && to <= end) {    // inside what is read
				setg(eback(), eback() + (to - first), egptr());
			} else {
				setg(buf, buf, buf);
				end = to;
			}
			return pos_type(to);
		}

		char*  buf;
		size_t bufsize;
		off    end = 0;    // the place in the file of egptr()
	};

	class Cached_reader final : public Reader {
	public:
		explicit Cached_reader(int n) : Reader(small, sizeof(small)), number(n) {
			size = files[n]->size;
		}

	private:
		size_t read_at(off pos, char* to, size_t n) override {
			return cached_read(number, pos, to, n);
		}

		int  number;
		char small[128];
	};

	class Plain_reader final : public Reader {
	public:
		Plain_reader(int f, off length) : Reader(large, sizeof(large)), fd(f) {
			size = length;
		}

		~Plain_reader() override {
			close(fd);
		}

	private:
		size_t read_at(off pos, char* to, size_t n) override {
			if (at != pos && lseek(fd, pos, SEEK_SET) != pos) {
				return 0;
			}
			size_t got = 0;
			while (got < n) {
				const auto m = read(fd, to + got, n - got);
				if (m <= 0) {
					break;
				}
				got += m;
			}
			at = pos + got;
			stats.reads++;
			stats.bytes += got;
			return got;
		}

		int  fd;
		off  at = 0;
		char large[4096];
	};

	class Writer final : public std::streambuf {
	public:
		explicit Writer(int f) : fd(f) {
			setp(buf, buf + sizeof(buf));
		}

		~Writer() override {
			put();
			if (close(fd) != 0) {
				u7_log("A file did not close: errno %d", errno);
			}
		}

	protected:
		int_type overflow(int_type c) override {
			if (!put()) {
				return traits_type::eof();
			}
			if (!traits_type::eq_int_type(c, traits_type::eof())) {
				*pptr() = traits_type::to_char_type(c);
				pbump(1);
			}
			return traits_type::not_eof(c);
		}

		int sync() override {
			return put() ? 0 : -1;
		}

		pos_type seekoff(off_type o, std::ios_base::seekdir dir, std::ios_base::openmode) override {
			if (dir == std::ios_base::cur && o == 0) {
				return pos_type(at + (pptr() - pbase()));
			}
			if (!put()) {
				return pos_type(off_type(-1));
			}
			const int  whence = dir == std::ios_base::beg ? SEEK_SET : dir == std::ios_base::cur ? SEEK_CUR : SEEK_END;
			const auto to     = lseek(fd, o, whence);
			if (to >= 0) {
				at = to;
			}
			return pos_type(off_type(to));
		}

		pos_type seekpos(pos_type p, std::ios_base::openmode m) override {
			return seekoff(off_type(p), std::ios_base::beg, m);
		}

	private:
		bool put() {
			const char* p = pbase();
			while (p < pptr()) {
				const auto n = write(fd, p, pptr() - p);
				if (n <= 0) {
					u7_log("A write failed: errno %d", errno);
					setp(buf, buf + sizeof(buf));
					return false;
				}
				p += n;
				at += n;
				stats.writes++;
			}
			setp(buf, buf + sizeof(buf));
			return true;
		}

		int  fd;
		off  at = 0;
		char buf[4096];
	};

	// A stream that owns its buffer.
	template <class Base, class Buf>
	class Owner final : public Base {
	public:
		explicit Owner(std::unique_ptr<Buf> b) : Base(b.get()), buffer(std::move(b)) {}

		~Owner() override {
			this->rdbuf(nullptr);
		}

	private:
		std::unique_ptr<Buf> buffer;
	};

	template <class Base>
	std::unique_ptr<Base> failed() {
		auto s = std::make_unique<Base>(nullptr);    // sets the bad bit
		return s;
	}

	// ---- which file goes where ----

	// Files that never change while the game runs: the folders static and data.
	// The folder patch is not there, unless a player makes one.
	bool never_changes(const std::string& path) {
		std::string low = "/" + path;
		for (char& c : low) {
			c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
		}
		return low.find("/static/") != std::string::npos || low.find("/data/") != std::string::npos
			   || low.find("/patch/") != std::string::npos;
	}

	std::set<std::string> missing;    // only paths of never_changes()

	std::unique_ptr<std::istream> open_in(const char* s, std::ios_base::openmode) {
		const std::string path(s);
		if (!never_changes(path)) {
			const int fd = open(s, O_RDONLY);
			struct stat st;
			if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
				if (fd >= 0) {
					close(fd);
				}
				stats.failed++;
				return failed<std::istream>();
			}
			stats.opens++;
			return std::make_unique<Owner<std::istream, Plain_reader>>(std::make_unique<Plain_reader>(fd, st.st_size));
		}
		const std::lock_guard<std::mutex> hold(lock);
		if (!cache_init()) {
			u7_log("No memory for the file cache");
			return failed<std::istream>();
		}
		int number = -1;
		for (size_t i = 0; i < files.size(); i++) {
			if (files[i]->path == path) {
				number = static_cast<int>(i);
				break;
			}
		}
		if (number < 0) {
			if (missing.count(path)) {
				stats.known++;
				return failed<std::istream>();
			}
			struct stat st;
			if (stat(s, &st) != 0 || !S_ISREG(st.st_mode)) {
				stats.failed++;
				missing.insert(path);
				return failed<std::istream>();
			}
			auto f  = std::make_unique<File>();
			f->path = path;
			f->size = st.st_size;
			number  = static_cast<int>(files.size());
			files.push_back(std::move(f));
		}
		return std::make_unique<Owner<std::istream, Cached_reader>>(std::make_unique<Cached_reader>(number));
	}

	std::unique_ptr<std::ostream> open_out(const char* s, std::ios_base::openmode mode) {
		int flags = O_WRONLY | O_CREAT;
		flags |= (mode & std::ios_base::app) ? O_APPEND : O_TRUNC;
		if (never_changes(s)) {
			// Exult writes here only as an editor. The cache does not know it.
			u7_log("Not written: %s", s);
			return failed<std::ostream>();
		}
		const int fd = open(s, flags, 0666);
		if (fd < 0) {
			u7_log("Could not write %s: errno %d", s, errno);
			return failed<std::ostream>();
		}
		return std::make_unique<Owner<std::ostream, Writer>>(std::make_unique<Writer>(fd));
	}

	// '*' and '?' as in glob(), upper and lower case are the same.
	bool matches(const char* mask, const char* name) {
		for (; *mask; mask++, name++) {
			if (*mask == '*') {
				while (mask[1] == '*') {
					mask++;
				}
				for (; *name; name++) {
					if (matches(mask + 1, name)) {
						return true;
					}
				}
				return matches(mask + 1, name);
			}
			if (!*name || (*mask != '?' && tolower(static_cast<unsigned char>(*mask)) != tolower(static_cast<unsigned char>(*name)))) {
				return false;
			}
		}
		return !*name;
	}
}    // namespace

void u7_files_start() {
	U7set_istream_factory(open_in);
	U7set_ostream_factory(open_out);
}

bool u7_file_exists(const std::string& path) {
	const bool fixed = never_changes(path);
	if (fixed) {
		const std::lock_guard<std::mutex> hold(lock);
		for (const auto& f : files) {
			if (f->path == path) {
				return true;
			}
		}
		if (missing.count(path)) {
			stats.known++;
			return false;
		}
	}
	// A folder's name can end in "/", which FAT's stat() does not take.
	std::string name = path;
	while (name.size() > 1 && name.back() == '/') {
		name.pop_back();
	}
	struct stat st;
	const bool  there = stat(name.c_str(), &st) == 0;
	if (!there) {
		stats.failed++;
		if (fixed) {
			const std::lock_guard<std::mutex> hold(lock);
			missing.insert(path);
		}
	}
	return there;
}

U7_file_stats u7_files_stats() {
	return stats;
}

// In the place of files/listfiles.cc. Only the last part of the mask may
// have a '*': all that the engine asks for.
int U7ListFiles(const std::string& mask, FileList& found, bool quiet) {
	const std::string path  = get_system_path(mask);
	const auto        slash = path.rfind('/');
	const std::string dir   = slash == std::string::npos ? "." : path.substr(0, slash);
	const std::string name  = slash == std::string::npos ? path : path.substr(slash + 1);
	DIR*              d     = opendir(dir.c_str());
	if (!d) {
		return 0;    // as glob(): no matches
	}
	while (const dirent* e = readdir(d)) {
		if (e->d_name[0] != '.' && matches(name.c_str(), e->d_name)) {
			found.push_back(slash == std::string::npos ? std::string(e->d_name) : dir + "/" + e->d_name);
		}
	}
	closedir(d);
	(void)quiet;
	return 0;
}
