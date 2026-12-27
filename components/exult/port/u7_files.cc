// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The engine's files. Exult reads its data in pieces of 1 to 4 bytes with a
// seek before most of them, from files that it opens again and again: with
// std::ifstream a start is 164 MB of reads (measured with strace on the PC,
// SCOUT.md). Here the files that never change, STATIC of the two games and
// Exult's own data folder, go through one cache of 4 KB blocks, and a file
// stays open between two uses.
//
// The running game (the folder gamedat, some 200 small files) is in memory:
// each file opened or made on the card costs 20 to 60 ms, 15 s for a save and
// 31 s for a load on the badge. The card has it as one file, gamedat/game.u7r,
// written when the engine has written the whole game (u7_game_keep()). So the
// card always has a complete one, never half of an older and half of a newer.
//
// Every other file that is written (saved games, exult.cfg) is collected in
// memory and written when it is closed: to NAME.new with a checksum, then to
// NAME, then NAME.new goes. At each moment one of the two is complete, and
// recover() puts it right after a power cut. Renaming would be one write less,
// but on FAT it is not one step: the new name is on the card before the old
// one is gone, and removing one of two names frees the clusters of both.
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

#include <strings.h>

#include <atomic>
#include <cctype>
#include <cerrno>
#include <exception>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <istream>
#include <map>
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
	constexpr int AHEAD     = 8;      // blocks in one read of the card, going forward
	constexpr int NBUCKETS  = 512;
	constexpr int MAX_OPEN  = 8;
	constexpr int NO_BLOCK  = -1;

	struct File {
		std::string path;
		int         fd   = -1;
		off         size = 0;
		unsigned    used = 0;    // clock value of the last read
		uint8_t*    whole = nullptr;    // all of it, if it is kept in memory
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
	// the lock held. `wanted`: so many blocks from here are needed now.
	const uint8_t* get_block(int number, int block, int wanted) {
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
		int count = block > 0 && find(number, block - 1) != NO_BLOCK ? AHEAD : std::min(wanted, AHEAD);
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

	// ---- what is kept in memory whole ----

	// Two files of the game that is played are read from the first to the last
	// byte by a thread each on the other core, while the game starts: the
	// ground (U7CHUNKS, 1.5 MB) and the pictures of all things (SHAPES.VGA, 7
	// to 9 MB). What is there already needs no card, and no lock. Without this
	// a step into a new part of the map read up to 16 pieces of them, all over
	// the files, in one turn of the main loop.
	struct Kept {
		const char*      name;
		std::atomic<int> file{-1};
		std::atomic<int> blocks{0};    // so many are there
		uint8_t*         bytes = nullptr;
		std::string      path;
		off              size = 0;

		explicit Kept(const char* n) : name(n) {}

		bool whole() const {
			return blocks.load(std::memory_order_acquire) == static_cast<int>((size + BLOCK - 1) / BLOCK);
		}
	};

	Kept kept[] = {Kept("shapes.vga"), Kept("u7chunks")};    // the first is given back first

	constexpr size_t PIECE = 8 * BLOCK;    // one read of the card

	// The 144 small files with the fixed things of each part of the map (0.5
	// MB) come after the ground: to open one takes the card longer than to read it.
	void read_fixed_things(const std::string& ground, uint8_t* piece) {
		const std::string folder = ground.substr(0, ground.rfind('/') + 1);
		const bool        upper  = ground[folder.size()] == 'U';
		size_t            sum    = 0;
		int               count  = 0;
		for (int i = 0; i < 144 && !u7_memory_low(); i++) {
			char name[16];
			snprintf(name, sizeof(name), upper ? "U7IFIX%02X" : "u7ifix%02x", i);
			const std::string path = folder + name;
			const int         fd   = open(path.c_str(), O_RDONLY);
			struct stat       st;
			if (fd < 0) {
				continue;
			}
			uint8_t* bytes = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) ? static_cast<uint8_t*>(malloc(st.st_size + 1)) : nullptr;
			off      at    = 0;
			while (bytes && at < st.st_size) {
				const auto n = read(fd, piece, PIECE);
				if (n <= 0 || at + n > st.st_size) {
					break;
				}
				memcpy(bytes + at, piece, n);
				at += n;
			}
			close(fd);
			if (!bytes || at != st.st_size) {
				free(bytes);
				continue;    // read as any other file
			}
			const std::lock_guard<std::mutex> hold(lock);
			File*                             f = nullptr;
			for (auto& g : files) {
				if (g->path == path) {
					f = g.get();
				}
			}
			if (!f) {
				files.push_back(std::make_unique<File>());
				f       = files.back().get();
				f->path = path;
				f->size = st.st_size;
			}
			f->whole = bytes;
			sum += at;
			count++;
		}
		u7_log("%d small files, %u bytes in memory", count, static_cast<unsigned>(sum));
	}

	void read_kept(void* arg) {
		Kept&        k     = *static_cast<Kept*>(arg);
		const double from  = u7_cost();
		const int    fd    = open(k.path.c_str(), O_RDONLY);
		auto*        piece = static_cast<uint8_t*>(u7_card_buffer(PIECE));
		off          at    = 0;
		while (fd >= 0 && piece && at < k.size) {
			const auto n = read(fd, piece, PIECE);
			if (n <= 0 || (n % BLOCK != 0 && at + n < k.size)) {
				break;    // the rest is read as before
			}
			memcpy(k.bytes + at, piece, n);
			at += n;
			k.blocks.store(static_cast<int>((at + BLOCK - 1) / BLOCK), std::memory_order_release);
		}
		if (fd >= 0) {
			close(fd);
		}
		u7_log("%s: %u of %u bytes in memory, cost %.1f", k.path.c_str(), static_cast<unsigned>(at),
			   static_cast<unsigned>(k.size), u7_cost() - from);
		if (piece && &k == &kept[1]) {
			read_fixed_things(k.path, piece);
		}
		free(piece);
	}

	// Not the other game's SHAPES.VGA, which The Black Gate opens for the
	// pictures of people.
	void keep_if_wanted(int number, const File& f) {
		for (Kept& k : kept) {
			const size_t n = strlen(k.name);
			if (k.bytes || f.path.size() < n || strcasecmp(f.path.c_str() + f.path.size() - n, k.name) != 0
				|| strcasecmp(f.path.c_str(), get_system_path(std::string("<STATIC>/") + k.name).c_str()) != 0) {
				continue;
			}
			k.bytes = static_cast<uint8_t*>(u7_spare_memory(static_cast<size_t>(f.size)));
			k.path  = f.path;
			k.size  = f.size;
			if (!k.bytes) {
				u7_log("No memory to keep %s", f.path.c_str());
				return;
			}
			k.file = number;
			if (!u7_run_beside(read_kept, &k)) {
				u7_log("No thread to read %s", f.path.c_str());
			}
		}
	}

	// The game needs the memory more: back to reading from the card, one file
	// at a time. Only the game's own thread reads these two, so nobody else is
	// in there.
	void give_back_if_low() {
		static int calls = 0;
		if (++calls % 16 != 0) {
			return;
		}
		for (Kept& k : kept) {
			if (k.file >= 0 && k.whole()) {
				if (u7_memory_low()) {
					k.file = -1;
					free(k.bytes);    // `bytes` stays set: once is enough
					u7_log("Little memory left: %s is read from the card again", k.path.c_str());
				}
				return;
			}
		}
	}

	size_t cached_read(int number, off pos, char* to, size_t n) {
		size_t done = 0;
		for (Kept& k : kept) {
			if (number != k.file) {
				continue;
			}
			give_back_if_low();
			if (number != k.file) {
				break;
			}
			const off end = std::min(k.size, static_cast<off>(k.blocks.load(std::memory_order_acquire)) * BLOCK);
			if (pos < end) {
				done = std::min<size_t>(n, static_cast<size_t>(end - pos));
				memcpy(to, k.bytes + pos, done);
				pos += done;
				if (done == n) {
					return n;
				}
			}
			break;
		}
		const std::lock_guard<std::mutex> hold(lock);
		const off                         size = files[number]->size;
		if (const uint8_t* whole = files[number]->whole) {
			if (pos < size) {
				done = std::min<size_t>(n, static_cast<size_t>(size - pos));
				memcpy(to, whole + pos, done);
			}
			return done;
		}
		while (done < n && pos < size) {
			const int      block = static_cast<int>(pos / BLOCK);
			const int      in    = static_cast<int>(pos % BLOCK);
			const uint8_t* p     = get_block(number, block, (in + static_cast<int>(std::min<size_t>(n - done, BLOCK * AHEAD)) + BLOCK - 1) / BLOCK);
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

	// ---- writing safely ----

	// For the test of power cuts (tools/host/cut_test.py): the program ends in
	// the middle of the so-manieth step on the card.
	int cut_at = 0;    // -1: the card is full

	bool cut_now() {
#ifdef U7_SCRIPT
		return cut_at > 0 && --cut_at == 0;
#else
		return false;
#endif
	}

	void cut() {
		u7_log("CUT: the power is gone");
		u7_leave();
	}

	bool remove_file(const std::string& path) {
		if (cut_now()) {
			cut();
		}
		return unlink(path.c_str()) == 0;
	}

	bool write_file(const std::string& path, const std::string& data) {
		constexpr size_t PIECE = 16384;
		if (cut_at < 0) {
			u7_log("%s: the card is full, says the test", path.c_str());
			return false;
		}
		const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
		if (fd < 0) {
			u7_log("Could not write %s: errno %d", path.c_str(), errno);
			return false;
		}
		// Through memory that the card's driver takes as it is, if there is any.
		char* piece = static_cast<char*>(u7_card_buffer(PIECE));
		bool  ok    = true;
		for (size_t at = 0; ok && at < data.size(); at += PIECE) {
			size_t      n    = std::min(PIECE, data.size() - at);
			const char* from = data.data() + at;
			if (piece) {
				memcpy(piece, from, n);
				from = piece;
			}
			const bool last = cut_now();
			if (last) {
				n /= 2;
			}
			ok = write(fd, from, n) == static_cast<ssize_t>(n);
			stats.writes++;
			if (last) {
				cut();
			}
		}
		free(piece);
		const int error = errno;
		if (!ok) {
			u7_log("%s: a write failed, errno %d", path.c_str(), error);
		}
		// On the card, not only in a buffer, before an older file goes.
		if (fsync(fd) != 0) {
			ok = false;
		}
		if (close(fd) != 0) {
			ok = false;
		}
		return ok;
	}

	uint32_t checksum(const char* p, size_t n) {    // FNV-1a
		uint32_t h = 2166136261U;
		while (n--) {
			h = (h ^ static_cast<uint8_t>(*p++)) * 16777619U;
		}
		return h;
	}

	void add_number(std::string& s, uint32_t v) {
		for (int i = 0; i < 4; i++) {
			s.push_back(static_cast<char>(v >> (8 * i) & 0xff));
		}
	}

	uint32_t get_number(const char* p) {
		uint32_t v = 0;
		for (int i = 0; i < 4; i++) {
			v |= static_cast<uint32_t>(static_cast<uint8_t>(p[i])) << (8 * i);
		}
		return v;
	}

	bool read_file(const std::string& path, std::string& data) {
		const int   fd = open(path.c_str(), O_RDONLY);
		struct stat st;
		if (fd < 0) {
			return false;
		}
		stats.opens++;
		bool ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode);
		if (ok) {
			constexpr size_t PIECE = 16384;
			char*            piece = static_cast<char*>(u7_card_buffer(PIECE));
			data.resize(st.st_size);
			for (size_t at = 0; ok && at < data.size();) {
				const size_t n = std::min(PIECE, data.size() - at);
				const auto   m = read(fd, piece ? piece : &data[at], n);
				ok             = m > 0;
				if (ok) {
					if (piece) {
						memcpy(&data[at], piece, m);
					}
					at += m;
					stats.reads++;
					stats.bytes += m;
				}
			}
			free(piece);
		}
		close(fd);
		return ok;
	}

	std::set<std::string> recovered;    // folders, see recover()

	std::string folder_of(const std::string& path) {
		const auto slash = path.rfind('/');
		return slash == std::string::npos ? "." : slash == 0 ? "/" : path.substr(0, slash);
	}

	// The end of NAME.new: a complete one can be told from half of one.
	constexpr char   NEW_MAGIC[] = "U7NEW01";    // 8 bytes with its 0
	constexpr size_t NEW_END     = sizeof(NEW_MAGIC) + 4;

	bool replace_file(const std::string& path, std::string data) {
		const std::string fresh = path + ".new";
		const size_t      size  = data.size();
		data.append(NEW_MAGIC, sizeof(NEW_MAGIC));
		add_number(data, checksum(data.data(), data.size()));
		if (!write_file(fresh, data)) {
			unlink(fresh.c_str());    // the card is full: the older one stays
			return false;
		}
		data.resize(size);
		if (!write_file(path, data)) {
			recovered.erase(folder_of(path));    // NAME.new stays, for recover()
			return false;
		}
		remove_file(fresh);
		return true;
	}

	bool ends_with(const std::string& s, const char* end) {
		const size_t n = strlen(end);
		return s.size() > n && s.compare(s.size() - n, n, end) == 0;
	}

	// What a power cut in replace_file() left. Once for each folder: only a
	// new start of the program can find something.
	void recover(const std::string& folder) {
		if (!recovered.insert(folder).second) {
			return;
		}
		DIR* d = opendir(folder.c_str());
		if (!d) {
			recovered.erase(folder);    // it can be made later
			return;
		}
		std::vector<std::string> names;
		while (const dirent* e = readdir(d)) {
			if (ends_with(e->d_name, ".new")) {
				names.push_back(folder + "/" + e->d_name);
			}
		}
		closedir(d);
		for (const auto& fresh : names) {
			const std::string path = fresh.substr(0, fresh.size() - 4);
			std::string       data;
			const bool        whole = read_file(fresh, data) && data.size() >= NEW_END
							   && memcmp(&data[data.size() - NEW_END], NEW_MAGIC, sizeof(NEW_MAGIC)) == 0
							   && checksum(data.data(), data.size() - 4) == get_number(&data[data.size() - 4]);
			if (whole) {
				data.resize(data.size() - NEW_END);
				if (!write_file(path, data)) {
					continue;    // the next start tries again
				}
			}
			u7_log("After a cut: %s %s", path.c_str(), whole ? "is the newer one" : "stays as it was");
			remove_file(fresh);
		}
	}

	bool write_failed = false;

	// ---- the running game ----

	using Bytes = std::shared_ptr<const std::string>;

	struct Game_files {
		std::string                  folder;    // .../gamedat, empty: none yet
		std::string                  folder_low;    // the one that it is in, in lower case
		std::map<std::string, Bytes> files;     // the names in lower case
		bool                         changed = false;
	} game;

	constexpr char GAME_FILE[]  = "/game.u7r";
	constexpr char GAME_MAGIC[] = "U7RUN01";    // 8 bytes with its 0

	// magic, number of files, for each: length of the name, name, length, bytes;
	// then the checksum of all that.
	bool unpack(const std::string& all, std::map<std::string, Bytes>& to) {
		constexpr size_t HEAD = sizeof(GAME_MAGIC) + 4;
		if (all.size() < HEAD + 4 || memcmp(all.data(), GAME_MAGIC, sizeof(GAME_MAGIC)) != 0
			|| checksum(all.data(), all.size() - 4) != get_number(&all[all.size() - 4])) {
			return false;
		}
		const size_t end = all.size() - 4;
		size_t       at  = HEAD;
		for (uint32_t n = get_number(&all[sizeof(GAME_MAGIC)]); n; n--) {
			if (at + 1 > end) {
				return false;
			}
			const size_t len = static_cast<uint8_t>(all[at++]);
			if (at + len + 4 > end) {
				return false;
			}
			const std::string name = all.substr(at, len);
			at += len;
			const size_t size = get_number(&all[at]);
			at += 4;
			if (size > end - at) {
				return false;
			}
			to[name] = std::make_shared<const std::string>(all, at, size);
			at += size;
		}
		return at == end;
	}

	bool keep_game() {
		if (!game.changed) {
			return true;
		}
		std::string all(GAME_MAGIC, sizeof(GAME_MAGIC));
		size_t      size = 16;
		for (const auto& f : game.files) {
			size += 5 + f.first.size() + f.second->size();
		}
		all.reserve(size);
		add_number(all, game.files.size());
		for (const auto& f : game.files) {
			all.push_back(static_cast<char>(f.first.size()));
			all += f.first;
			add_number(all, f.second->size());
			all += *f.second;
		}
		add_number(all, checksum(all.data(), all.size()));
		const double from = u7_cost();
		const bool   ok   = replace_file(game.folder + GAME_FILE, all);
		u7_log("The running game: %u files, %u bytes %s, cost %.1f", static_cast<unsigned>(game.files.size()),
			   static_cast<unsigned>(all.size()), ok ? "written" : "NOT written", u7_cost() - from);
		game.changed = !ok;
		return ok;
	}

	// If this is a file of the running game: its name there, and its game is
	// in memory from here on. Else an empty string.
	std::string game_name(const std::string& path, bool load = true) {
		std::string low = path;
		for (char& c : low) {
			c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
		}
		constexpr char PART[] = "/gamedat/";
		const auto     at     = low.find(PART);
		if (at == std::string::npos) {
			return "";
		}
		const auto name = low.substr(at + sizeof(PART) - 1);
		// On the PC files/utils.cc tries parts of a path in upper case too, but
		// first as it is.
		if (!name.empty() && load && game.folder_low != low.substr(0, at)) {
			const std::string folder = path.substr(0, at) + "/gamedat";
			// The other game, from Exult's own menu. What was not kept was not saved.
			game.files.clear();
			game.folder     = folder;
			game.folder_low = low.substr(0, at);
			game.changed = false;
			recover(folder);
			std::string all;
			if (read_file(folder + GAME_FILE, all) && !unpack(all, game.files)) {
				u7_log("%s%s is damaged: not used", folder.c_str(), GAME_FILE);
				game.files.clear();
			}
			u7_log("The running game: %u files, %u bytes read", static_cast<unsigned>(game.files.size()),
				   static_cast<unsigned>(all.size()));
		}
		return name;
	}

	class Memory_reader final : public std::streambuf {
	public:
		explicit Memory_reader(Bytes b) : bytes(std::move(b)) {
			char* p = const_cast<char*>(bytes->data());    // a streambuf never writes in it
			setg(p, p, p + bytes->size());
		}

	protected:
		pos_type seekoff(off_type o, std::ios_base::seekdir dir, std::ios_base::openmode) override {
			off to = o;
			if (dir == std::ios_base::cur) {
				to += gptr() - eback();
			} else if (dir == std::ios_base::end) {
				to += egptr() - eback();
			}
			if (to < 0 || to > egptr() - eback()) {
				return pos_type(off_type(-1));
			}
			setg(eback(), eback() + to, egptr());
			return pos_type(to);
		}

		pos_type seekpos(pos_type p, std::ios_base::openmode m) override {
			return seekoff(off_type(p), std::ios_base::beg, m);
		}

	private:
		Bytes bytes;
	};

	// Collects a file. When it is closed it goes to the running game or, in
	// one go, to the card. Not when an exception closes it: then it is half
	// a file, and the older one is worth more.
	class Writer final : public std::streambuf {
	public:
		Writer(std::string p, std::string n) : path(std::move(p)), name(std::move(n)), exceptions(std::uncaught_exceptions()) {}

		~Writer() override {
			if (std::uncaught_exceptions() > exceptions) {
				u7_log("Not finished, so not written: %s", path.c_str());
				return;
			}
			if (!name.empty()) {
				game.files[name] = std::make_shared<const std::string>(std::move(data));
				game.changed     = true;
			} else if (!replace_file(path, data)) {
				write_failed = true;
			}
		}

		void start_with(std::string s) {
			data = std::move(s);
			at   = data.size();
		}

	protected:
		int_type overflow(int_type c) override {
			if (!traits_type::eq_int_type(c, traits_type::eof())) {
				const char ch = traits_type::to_char_type(c);
				xsputn(&ch, 1);
			}
			return traits_type::not_eof(c);
		}

		std::streamsize xsputn(const char* from, std::streamsize n) override {
			if (at + n > data.size()) {
				data.resize(at + n);
			}
			memcpy(&data[at], from, n);
			at += n;
			return n;
		}

		pos_type seekoff(off_type o, std::ios_base::seekdir dir, std::ios_base::openmode) override {
			off to = o;
			if (dir == std::ios_base::cur) {
				to += at;
			} else if (dir == std::ios_base::end) {
				to += data.size();
			}
			if (to < 0) {
				return pos_type(off_type(-1));
			}
			at = to;
			return pos_type(to);
		}

		pos_type seekpos(pos_type p, std::ios_base::openmode m) override {
			return seekoff(off_type(p), std::ios_base::beg, m);
		}

	private:
		std::string path, name, data;
		size_t      at = 0;
		int         exceptions;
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
			const std::string name = game_name(path);
			if (!name.empty()) {
				const auto f = game.files.find(name);
				if (f == game.files.end()) {
					return failed<std::istream>();
				}
				return std::make_unique<Owner<std::istream, Memory_reader>>(std::make_unique<Memory_reader>(f->second));
			}
			recover(folder_of(path));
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
			keep_if_wanted(number, *files[number]);
		}
		return std::make_unique<Owner<std::istream, Cached_reader>>(std::make_unique<Cached_reader>(number));
	}

	std::unique_ptr<std::ostream> open_out(const char* s, std::ios_base::openmode mode) {
		if (never_changes(s)) {
			// Exult writes here only as an editor. The cache does not know it.
			u7_log("Not written: %s", s);
			return failed<std::ostream>();
		}
		const std::string path(s);
		const std::string name = game_name(path);
		if (name.empty()) {
			recover(folder_of(path));
			struct stat st;
			if (stat(folder_of(path).c_str(), &st) != 0) {
				u7_log("Could not write %s: no folder", s);
				return failed<std::ostream>();
			}
		}
		auto writer = std::make_unique<Writer>(path, name);
		if (mode & std::ios_base::app) {
			std::string before;
			if (name.empty()) {
				read_file(path, before);
			} else if (game.files.count(name)) {
				before = *game.files[name];
			}
			writer->start_with(std::move(before));
		}
		return std::make_unique<Owner<std::ostream, Writer>>(std::move(writer));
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
	if (!fixed) {
		const std::string name = game_name(path);
		if (!name.empty()) {
			return game.files.count(name) != 0;
		}
		recover(folder_of(path));
	}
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
	// Exult asks for each file in <PATCH> first, a folder that few have. The
	// folder itself is asked for once.
	const std::string folder = folder_of(path);
	if (fixed && path.back() != '/' && folder.size() > 6 && strcasecmp(folder.c_str() + folder.size() - 6, "/patch") == 0
		&& !u7_file_exists(folder + "/")) {
		return false;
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

bool u7_file_remove(const std::string& path) {
	const std::string name = game_name(path);
	if (name.empty()) {
		return false;
	}
	game.changed |= game.files.erase(name) != 0;
	return true;
}

bool u7_file_in_game(const std::string& path) {
	return !game_name(path, false).empty();
}

bool u7_game_keep() {
	return keep_game();
}

bool u7_file_write_failed() {
	const bool failed_before = write_failed;
	write_failed             = false;
	return failed_before;
}

void u7_files_give_back() {
	for (Kept& k : kept) {
		if (k.file >= 0 && k.whole()) {
			k.file = -1;
			free(k.bytes);
		}
	}
}

void u7_files_recover(const char* folder) {
	recover(folder);
}

void u7_files_cut(int steps) {
	cut_at = steps;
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
	recover(dir);
	DIR* d = opendir(dir.c_str());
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
