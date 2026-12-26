// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What Exult's configure would write, for the Tanmatsu and for the PC tests
// of this port: no PNG, no Ogg Vorbis, no Exult Studio, no usecode debugger.

#pragma once

#define PACKAGE "exult"
#define PACKAGE_NAME "Exult"
#define PACKAGE_STRING "Exult 1.12.1"
#define PACKAGE_VERSION "1.12.1"
#define VERSION "1.12.1"

#define HAVE_CXX17 1
#define HAVE_ATEXIT 1
#define HAVE_DIRENT_H 1
#define HAVE_GETCWD 1
#define HAVE_INTTYPES_H 1
#define HAVE_LIMITS_H 1
#define HAVE_MEMCHR 1
#define HAVE_MEMMOVE 1
#define HAVE_MEMSET 1
#define HAVE_MKDIR 1
#define HAVE_POW 1
#define HAVE_SDL_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDIO_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRCASECMP 1
#define HAVE_STRCHR 1
#define HAVE_STRINGS_H 1
#define HAVE_STRING_H 1
#define HAVE_STRSTR 1
#define HAVE_STRTOL 1
#define HAVE_STRTOUL 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TIME_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_UNISTD_H 1
#define HAVE_ZIP_SUPPORT 1
#define STDC_HEADERS 1

// Music: the game's own AdLib instruments on Exult's OPL synthesizer.
#define USE_FMOPL_MIDI 1
