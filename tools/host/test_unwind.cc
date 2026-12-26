// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// port/u7_unwind.c against the PC's own unwinder, 32-bit: the same answer for
// each byte of each function, and an exception that goes through the index.
//
//   gcc -m32 -O2 -c components/exult/port/u7_unwind.c -o /tmp/u.o
//   g++ -m32 -O2 -static-libgcc -static-libstdc++ tools/host/test_unwind.cc /tmp/u.o -Wl,--wrap=_Unwind_Find_FDE,--eh-frame-hdr -o /tmp/t && /tmp/t

#include "../../components/exult/port/u7_unwind.h"

#include <link.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

struct Bases {
	void *tbase, *dbase, *func;
};

extern "C" const void* __real__Unwind_Find_FDE(void* pc, Bases*);
extern "C" const void* __wrap__Unwind_Find_FDE(void* pc, Bases*);

static const uint8_t* eh_frame;
static uintptr_t      text, text_end;

static int look(dl_phdr_info* info, size_t, void*) {
	for (int i = 0; i < info->dlpi_phnum; i++) {
		const auto& h = info->dlpi_phdr[i];
		if (h.p_type == PT_GNU_EH_FRAME && !eh_frame) {
			const auto* hdr = reinterpret_cast<const uint8_t*>(info->dlpi_addr + h.p_vaddr);
			int32_t     off;    // eh_frame_ptr, pcrel sdata4
			memcpy(&off, hdr + 4, 4);
			eh_frame = hdr + 4 + off;
		} else if (h.p_type == PT_LOAD && (h.p_flags & PF_X)) {
			text     = info->dlpi_addr + h.p_vaddr;
			text_end = text + h.p_memsz;
		}
	}
	return 0;
}

__attribute__((noinline)) static int deep(int n, std::vector<int>& v) {
	const std::string keep(n, 'x');
	if (n == 0) {
		throw std::runtime_error("the bottom");
	}
	v.push_back(n);
	return deep(n - 1, v) + keep.size();
}

int main() {
	dl_iterate_phdr(look, nullptr);
	const unsigned n = u7_unwind_start(eh_frame);
	unsigned long  found = 0, wrong = 0, none = 0;
	for (uintptr_t pc = text; pc < text_end; pc++) {
		Bases       a{}, b{};
		const void* x = __real__Unwind_Find_FDE(reinterpret_cast<void*>(pc), &a);
		const void* y = __wrap__Unwind_Find_FDE(reinterpret_cast<void*>(pc), &b);
		if (x != y || (x && a.func != b.func)) {
			wrong++;
		}
		(x ? found : none)++;
	}
	int              caught = 0;
	std::vector<int> v;
	for (int i = 0; i < 100; i++) {
		try {
			deep(20, v);
		} catch (const std::exception& e) {
			caught += !strcmp(e.what(), "the bottom");
		}
	}
	printf("%u functions; %lu places the same, %lu in none, %lu wrong; %d of 100 caught\n", n, found - wrong, none, wrong, caught);
	return !(n > 500 && found > 100000 && !wrong && caught == 100);
}
