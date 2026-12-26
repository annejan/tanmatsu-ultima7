// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Fast C++ exceptions. The unwinder asks for each function between a throw and
// its catch, twice, where its unwind data is. The toolchain's libgcc has no
// index for that: it reads .eh_frame (300 KB in flash, 11,000 functions here)
// from the start each time. One exception cost about 30 ms on the badge, and
// Exult throws one for each file that it tries and does not find.
//
// This makes a sorted index once and answers from it. The linker puts it in
// front of libgcc's function (--wrap=_Unwind_Find_FDE), which still answers
// for a place that is not in the index.
//
// It knows nothing of the game or the badge; tools/host/test_unwind.c compares
// it with the PC's own unwinder.

#include "u7_unwind.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// As in libgcc's unwind-dw2-fde.h.
struct dwarf_eh_bases {
    void* tbase;
    void* dbase;
    void* func;
};

typedef struct {
    uintptr_t   start, size;
    const void* fde;
} entry_t;

static entry_t* table;
static unsigned count;

extern const void* __real__Unwind_Find_FDE(void* pc, struct dwarf_eh_bases* bases);

static uint32_t get32(const uint8_t* p)
{
    uint32_t v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static const uint8_t* skip_leb(const uint8_t* p)
{
    while (*p++ & 0x80) {
    }
    return p;
}

// How the addresses of a CIE's functions are written; -1 if unknown.
static int encoding_of(const uint8_t* cie)
{
    const uint8_t* p       = cie + 8;
    const int      version = *p++;
    const char*    how     = (const char*)p;
    p += strlen(how) + 1;
    if (*how != 'z') {
        return *how ? -1 : 0;
    }
    p = skip_leb(skip_leb(p));                 // the two alignments
    p = version == 1 ? p + 1 : skip_leb(p);    // the return address's register
    p = skip_leb(p);
    for (how++; *how; how++) {
        if (*how == 'R') {
            return *p;
        } else if (*how == 'P') {
            const int kind = *p++ & 0x0f;
            if (kind != 0x00 && kind != 0x03 && kind != 0x0b) {
                return -1;
            }
            p += 4;
        } else if (*how == 'L') {
            p++;
        } else if (*how != 'S' && *how != 'B') {
            return -1;
        }
    }
    return 0;
}

static int by_start(const void* a, const void* b)
{
    const uintptr_t x = ((const entry_t*)a)->start, y = ((const entry_t*)b)->start;
    return (x > y) - (x < y);
}

// Counts the functions, and writes them in `to` if that is not NULL. -1: a
// form that this does not know.
static int walk(const uint8_t* p, entry_t* to)
{
    const uint8_t* last_cie = NULL;
    int            encoding = -1, n = 0;
    for (uint32_t len; (len = get32(p)) != 0; p += 4 + len) {
        if (len == 0xffffffffU) {
            return -1;
        }
        const uint32_t back = get32(p + 4);
        if (back == 0) {
            continue;    // a CIE
        }
        const uint8_t* cie = p + 4 - back;
        if (cie != last_cie) {
            last_cie = cie;
            encoding = encoding_of(cie);
        }
        const int kind = encoding & 0x0f, base = encoding & 0xf0;
        if (encoding < 0 || (kind != 0x00 && kind != 0x03 && kind != 0x0b) || (base != 0x00 && base != 0x10)) {
            return -1;
        }
        const uint32_t start = get32(p + 8);
        const uint32_t size  = get32(p + 12);
        if (start == 0 || size == 0) {
            continue;    // a function that the linker took out
        }
        if (to) {
            to[n].start = start + (base == 0x10 ? (uintptr_t)(p + 8) : 0);
            to[n].size  = size;
            to[n].fde   = p;
        }
        n++;
    }
    return n;
}

unsigned u7_unwind_start(const void* eh_frame)
{
    if (sizeof(void*) != 4 || table) {
        return count;
    }
    const int n = walk(eh_frame, NULL);
    if (n <= 0) {
        return 0;
    }
    entry_t* t = malloc((size_t)n * sizeof(entry_t));
    if (!t) {
        return 0;
    }
    walk(eh_frame, t);
    qsort(t, n, sizeof(entry_t), by_start);
    count = n;
    __atomic_store_n(&table, t, __ATOMIC_RELEASE);
    return count;
}

const void* __wrap__Unwind_Find_FDE(void* pc, struct dwarf_eh_bases* bases)
{
    const entry_t*  t  = __atomic_load_n(&table, __ATOMIC_ACQUIRE);
    const uintptr_t at = (uintptr_t)pc;
    if (t) {
        unsigned low = 0, high = count;    // the last one that starts at or before pc
        while (low < high) {
            const unsigned mid = (low + high) / 2;
            if (t[mid].start <= at) {
                low = mid + 1;
            } else {
                high = mid;
            }
        }
        if (low > 0 && at - t[low - 1].start < t[low - 1].size) {
            bases->tbase = NULL;
            bases->dbase = NULL;
            bases->func  = (void*)t[low - 1].start;
            return t[low - 1].fde;
        }
    }
    return __real__Unwind_Find_FDE(pc, bases);
}
