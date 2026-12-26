# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Exult, the open-source engine for Ultima VII, as an ESP-IDF component.
#
# exult/ is the unchanged upstream (a git submodule, v1.12.1). What is built
# is a copy with patches/*.patch applied: tools/prepare_engine.py makes it in
# the build folder and says which files to compile. The PC tests use the same
# script (tools/host/build.py). In the place of upstream's files:
#  - port/u7_files.cc    files, with a cache for the card
#  - port/u7_imagewin.cc the picture: one 8-bit surface, no scalers
#  - port/u7_no_ogg.cc   no Ogg Vorbis
# port/engine_config/config.h is what upstream's configure would write.
# port/flx/ has the headers that upstream's build makes from its data files.
# SDL/ (2.32.10, unchanged) gives the headers only; port/sdl2_*.c have the
# SDL calls that the engine makes. zlib/ is the unchanged zlib 1.2.13.

set(EXULT ${CMAKE_CURRENT_LIST_DIR}/exult)
set(SDL ${CMAKE_CURRENT_LIST_DIR}/SDL)
set(ZLIB ${CMAKE_CURRENT_LIST_DIR}/zlib)
set(PREPARE ${CMAKE_CURRENT_LIST_DIR}/../../tools/prepare_engine.py)

if(NOT EXISTS ${EXULT}/exult.cc OR NOT EXISTS ${SDL}/include/SDL.h OR NOT EXISTS ${ZLIB}/zlib.h)
    message(FATAL_ERROR "Exult, SDL or zlib is missing. Run: git submodule update --init")
endif()

# ESP-IDF reads this file twice; the first pass must make nothing.
set(tree ${CMAKE_CURRENT_BINARY_DIR}/engine)
set(engine_srcs)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    # MEMORY_CUTS=0 in the Makefile: the engine's own memory use, to compare.
    set(skip)
    if(DEFINED U7_MEMORY_CUTS AND NOT U7_MEMORY_CUTS)
        set(skip --skip 1-memory.patch)
    endif()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    execute_process(COMMAND ${Python3_EXECUTABLE} ${PREPARE} ${EXULT} ${CMAKE_CURRENT_LIST_DIR}/patches ${tree} ${skip}
        RESULT_VARIABLE prepared)
    if(NOT prepared EQUAL 0)
        message(FATAL_ERROR "tools/prepare_engine.py failed")
    endif()
    file(STRINGS ${tree}/sources.txt names)
    foreach(name ${names})
        list(APPEND engine_srcs ${tree}/${name})
    endforeach()
    file(GLOB patches ${CMAKE_CURRENT_LIST_DIR}/patches/*.patch)
    # The folder too: a new patch was not noticed otherwise.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PREPARE} ${patches} ${CMAKE_CURRENT_LIST_DIR}/patches)
endif()

set(engine_incs ${CMAKE_CURRENT_LIST_DIR}/port/engine_config ${CMAKE_CURRENT_LIST_DIR}/port/shim
    ${CMAKE_CURRENT_LIST_DIR}/port/flx ${CMAKE_CURRENT_LIST_DIR}/port/flx/data
    ${CMAKE_CURRENT_LIST_DIR}/port/flx/data/bg ${tree})
foreach(d audio audio/midi_drivers conf files files/zip flic gamemgr gumps headers imagewin objs pathfinder
        shapes shapes/shapeinf usecode server tools)
    list(APPEND engine_incs ${tree}/${d})
endforeach()

set(zlib_srcs
    ${ZLIB}/adler32.c ${ZLIB}/compress.c ${ZLIB}/crc32.c ${ZLIB}/deflate.c
    ${ZLIB}/gzclose.c ${ZLIB}/gzlib.c ${ZLIB}/gzread.c ${ZLIB}/gzwrite.c
    ${ZLIB}/inffast.c ${ZLIB}/inflate.c ${ZLIB}/inftrees.c
    ${ZLIB}/trees.c ${ZLIB}/uncompr.c ${ZLIB}/zutil.c
)

# Port files that use the engine's classes: built as the engine is.
set(bridge_srcs
    port/u7_files.cc
    port/u7_imagewin.cc
    port/u7_no_ogg.cc
)
# The scripted test run: debug builds, and "make build RELEASE=1 SCRIPT=1".
if(NOT U7_RELEASE OR U7_RELEASE_SCRIPT)
    set(with_script 1)
else()
    set(with_script 0)
endif()
if(with_script)
    list(APPEND bridge_srcs port/u7_script.cc)
endif()

# Port files that use ESP-IDF.
set(port_srcs
    port/sdl2_audio.c
    port/sdl2_core.c
    port/sdl2_events.c
    port/sdl2_video.c
    port/u7_picture.c
    port/u7_tanmatsu.cpp
    port/u7_unwind.c
    port/usb_mouse.c
)

idf_component_register(
    SRCS ${engine_srcs} ${zlib_srcs} ${bridge_srcs} ${port_srcs}
    INCLUDE_DIRS port
    PRIV_INCLUDE_DIRS ${engine_incs} ${SDL}/include ${ZLIB}
    PRIV_REQUIRES esp_timer esp_app_format esp_pm pthread badge-bsp
                  tpk_display tpk_audio tpk_sdlog tpk_crashlog tpk_badge_hid tpk_profiler
    LDFRAGMENTS linker.lf
)

if(CMAKE_BUILD_EARLY_EXPANSION)
    return()
endif()

# Upstream's code is not ours to fix: no warnings for it. Small code first:
# the app must stay under 50 AppFS pages (3200 KB).
# int32_t is long on this compiler and int in SDL's prototypes and in
# Exult's own: the same size, another name.
set(engine_options -std=gnu++17
    -U__INT32_TYPE__ -D__INT32_TYPE__=int -U__UINT32_TYPE__ "-D__UINT32_TYPE__=unsigned int")
set_property(SOURCE ${engine_srcs} APPEND PROPERTY COMPILE_OPTIONS -w -Os ${engine_options})
set_property(SOURCE ${bridge_srcs} APPEND PROPERTY COMPILE_OPTIONS -O2 ${engine_options})
set_property(SOURCE ${zlib_srcs} APPEND PROPERTY COMPILE_OPTIONS -w -O2)
set_property(SOURCE ${zlib_srcs} APPEND PROPERTY COMPILE_DEFINITIONS HAVE_UNISTD_H)
set_property(SOURCE ${port_srcs} APPEND PROPERTY COMPILE_OPTIONS -O2)
# The drawing of shapes is the hot code, and later the music's synthesizer.
set_property(SOURCE ${tree}/imagewin/ibuf8.cc ${tree}/shapes/vgafile.cc ${tree}/audio/midi_drivers/fmopl.cpp
    APPEND PROPERTY COMPILE_OPTIONS -O2)

set(engine_defines NDEBUG HAVE_CONFIG_H
    U7_ONE_CASE=true # the card's FAT: "a" and "A" are one name
    EXULT_DATADIR="/sd/ultima7/data")
if(with_script)
    # The scripted test run stands between the engine and SDL's events
    # (port/u7_script.h).
    list(APPEND engine_defines SDL_PollEvent=u7_poll_event SDL_GetMouseState=u7_mouse_state)
endif()
set_property(SOURCE ${engine_srcs} APPEND PROPERTY COMPILE_DEFINITIONS ${engine_defines})
set_property(SOURCE ${bridge_srcs} APPEND PROPERTY COMPILE_DEFINITIONS NDEBUG HAVE_CONFIG_H)
# main() is app_main()'s: port/u7_tanmatsu.cpp starts the engine's.
set_property(SOURCE ${tree}/exult.cc APPEND PROPERTY COMPILE_DEFINITIONS main=u7_engine_main)

# exit() goes back to the launcher (port/u7_tanmatsu.cpp).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=exit")
# A C++ exception took 30 ms (port/u7_unwind.c).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=_Unwind_Find_FDE")

# The toolchain's libstdc++ was configured without this, so each shared_ptr had
# a FreeRTOS mutex: one allocation in internal memory for each object on the
# map, and a crash when that was full. The chip has the atomic instructions.
target_compile_options(${COMPONENT_LIB} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-D_GLIBCXX_HAVE_ATOMIC_LOCK_POLICY=1>)

if(U7_RELEASE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE U7_RELEASE=1)
endif()
if(with_script)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE U7_SCRIPT=1)
endif()
