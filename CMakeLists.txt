# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 D-Modem Authors
#
# The build of the Windows driver, its engine and their tests.
#
# This file is one CMake project with three parts. WD_PART selects the part:
#
#   host    (default) the build on this machine: the tests of the shared
#           code, the INF targets, and the targets that build the other
#           parts in subdirectories of the build directory:
#             driver       dmodem.sys and dmodem.pdb (part "driver")
#             check        the imports of dmodem.sys: 2000, 98 SE, ME
#             engine       dmodem-svc.exe (part "engine") and its imports:
#                          98, 2000
#             engine-test  the loopback line of the engine, on this machine
#             inf          inf/*.inf from the INF of D-Modem
#             inf-check    make sure that inf/*.inf agree with D-Modem
#   driver  dmodem.sys, with clang-retro and its nt4-ddk config
#   engine  dmodem-svc.exe, with clang-retro and its win32-picolibc config
#
# The Makefile calls CMake: make test, make driver CLANG_RETRO=..., and so on.
cmake_minimum_required(VERSION 3.16)

set(WD_PART host CACHE STRING "The part to build: host, driver or engine")
set_property(CACHE WD_PART PROPERTY STRINGS host driver engine)

# (the driver is C only: its toolchain has no C++ library)
project(dmodem_windows_driver C)
if (NOT WD_PART STREQUAL "driver")
    enable_language(CXX)
endif ()

set(COMMON_SOURCES
    common/dm_port.c common/dm_wire.c common/dm_link.c common/dm_usb.c)
# (the driver and the engine put their files here; default: the build
# directory)
set(WD_OUTPUT_DIR ${CMAKE_BINARY_DIR} CACHE PATH "Where the driver and the engine go")

if (WD_PART STREQUAL "driver")
    # ---- dmodem.sys, for Windows 2000 and XP (and 98 SE and ME)
    add_executable(dmodem nt/dmodem.c nt/usb.c nt/secure.c ${COMMON_SOURCES})
    set_target_properties(dmodem PROPERTIES
        SUFFIX .sys
        RUNTIME_OUTPUT_DIRECTORY ${WD_OUTPUT_DIR})
    target_include_directories(dmodem PRIVATE common include)
    target_compile_definitions(dmodem PRIVATE DM_KERNEL)
    target_compile_options(dmodem PRIVATE
        -march=i586 -O2 -g -gcodeview -std=gnu99 -Wall -Wextra -Werror
        -Wno-unused-parameter -Wno-missing-field-initializers)
    target_link_options(dmodem PRIVATE
        -Wl,--pdb=${WD_OUTPUT_DIR}/dmodem.pdb
        "-Wl,--Xlink=-pdbaltpath:%_PDB%")
    return()
endif ()

if (WD_PART STREQUAL "engine")
    # ---- dmodem-svc.exe, for Windows 95, 98, ME, NT 4.0 and later
    if (NOT WD_LIBDMODEM)
        message(FATAL_ERROR "Set WD_LIBDMODEM to libdmodem.a of the same toolchain")
    endif ()
    add_executable(dmodem-svc engine/dmodem_svc.cpp engine/loopback.cpp common/dm_wire.c)
    set_target_properties(dmodem-svc PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${WD_OUTPUT_DIR})
    target_include_directories(dmodem-svc PRIVATE
        engine common include ${DMODEM}/frontend/dmodemd)
    # (_GNU_SOURCE: CLOCK_MONOTONIC of picolibc)
    target_compile_definitions(dmodem-svc PRIVATE _GNU_SOURCE)
    target_compile_options(dmodem-svc PRIVATE -O2 -Wall -Wextra -Werror
        $<$<COMPILE_LANGUAGE:C>:-std=gnu99>
        $<$<COMPILE_LANGUAGE:CXX>:-std=c++17>)
    target_link_libraries(dmodem-svc PRIVATE ${WD_LIBDMODEM} ws2_32 winmm)
    target_link_options(dmodem-svc PRIVATE -Wl,--strip-debug)
    return()
endif ()

if (NOT WD_PART STREQUAL "host")
    message(FATAL_ERROR "WD_PART must be host, driver or engine")
endif ()

# ---- the build on this machine
if (POLICY CMP0225)
    cmake_policy(SET CMP0225 NEW)
endif ()
include(ExternalProject)
find_package(Python3 COMPONENTS Interpreter REQUIRED)

# clang-retro: CLANG_RETRO, else the environment variable CLANG_RETRO (or
# CLANG_DOS, its old name), else /opt/clang-retro.
if (NOT CLANG_RETRO)
    if (DEFINED ENV{CLANG_RETRO})
        set(CLANG_RETRO $ENV{CLANG_RETRO})
    elseif (DEFINED ENV{CLANG_DOS})
        set(CLANG_RETRO $ENV{CLANG_DOS})
    else ()
        set(CLANG_RETRO /opt/clang-retro)
    endif ()
endif ()
set(CLANG_RETRO ${CLANG_RETRO} CACHE PATH "The clang-retro toolchain package")
set(DMODEM ${CMAKE_CURRENT_SOURCE_DIR}/../D-Modem CACHE PATH "A D-Modem checkout")

# check-imports.py of clang-retro (share/clang-dos in older packages)
set(CHECK_IMPORTS ${CLANG_RETRO}/share/clang-retro/check-imports.py)
if (NOT EXISTS ${CHECK_IMPORTS} AND EXISTS ${CLANG_RETRO}/share/clang-dos/check-imports.py)
    set(CHECK_IMPORTS ${CLANG_RETRO}/share/clang-dos/check-imports.py)
endif ()

enable_testing()

# add_host_test(NAME): make tests/NAME.c with the shared code, with the
# sanitizers on, and add it to ctest.
function(add_host_test name)
    add_executable(${name} tests/${name}.c ${COMMON_SOURCES})
    target_include_directories(${name} PRIVATE common include tests)
    target_compile_options(${name} PRIVATE
        -std=c99 -O1 -g -Wall -Wextra -Werror -Wno-unused-function
        -fsanitize=address,undefined -fno-sanitize-recover=all)
    target_link_options(${name} PRIVATE -fsanitize=address,undefined)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT ASAN_OPTIONS=detect_leaks=0)
endfunction()

add_host_test(port_test)
add_host_test(link_test)
add_host_test(usb_test)

# The settings of libdmodem for the engine: only the library.
set(LIBDMODEM_ARGS -DCMAKE_BUILD_TYPE=Release -DDMODEM_DMODEMD=OFF
    -DDMODEM_TESTS=OFF -DDMODEM_USB=OFF -DDMODEM_ASTERISK=OFF
    -DDMODEM_FREESWITCH=OFF -DDMODEM_ARI=OFF)
set(RETRO_TOOLCHAIN ${CMAKE_CURRENT_SOURCE_DIR}/cmake/clang-retro.cmake)

# dmodem.sys: this project again, part "driver"
ExternalProject_Add(driver
    SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}
    BINARY_DIR ${CMAKE_BINARY_DIR}/driver
    CMAKE_ARGS -DWD_PART=driver -DWD_OUTPUT_DIR=${CMAKE_BINARY_DIR}
        -DCMAKE_TOOLCHAIN_FILE=${RETRO_TOOLCHAIN}
        -DCLANG_RETRO=${CLANG_RETRO} -DCLANG_RETRO_CONFIG=nt4-ddk
        -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY
        -DCMAKE_C_STANDARD_LIBRARIES=
    BUILD_BYPRODUCTS ${CMAKE_BINARY_DIR}/dmodem.sys ${CMAKE_BINARY_DIR}/dmodem.pdb
    INSTALL_COMMAND ""
    BUILD_ALWAYS ON
    EXCLUDE_FROM_ALL ON)

# The imports of dmodem.sys: Windows 2000, and the WDM of 98 SE and ME
add_custom_target(check
    COMMAND ${Python3_EXECUTABLE} ${CHECK_IMPORTS} --nt 2000 ${CMAKE_BINARY_DIR}/dmodem.sys
    COMMAND ${Python3_EXECUTABLE} ${CHECK_IMPORTS} --wdm 98se ${CMAKE_BINARY_DIR}/dmodem.sys
    COMMAND ${Python3_EXECUTABLE} ${CHECK_IMPORTS} --wdm me ${CMAKE_BINARY_DIR}/dmodem.sys
    DEPENDS driver
    VERBATIM)


# set_dmodem_missing(TARGET...): make each target stop the build with a
# message, because DMODEM is not a D-Modem checkout.
function(set_dmodem_missing)
    foreach (target ${ARGN})
        add_custom_target(${target}
            COMMAND ${CMAKE_COMMAND} -E echo "${target}: DMODEM (${DMODEM}) is not a D-Modem checkout. Give DMODEM=<path>."
            COMMAND ${CMAKE_COMMAND} -E false
            VERBATIM)
    endforeach ()
endfunction()

if (NOT EXISTS ${DMODEM}/CMakeLists.txt)
    set_dmodem_missing(engine engine-test inf inf-check)
    return()
endif ()

# libdmodem for this machine (the engine test)
ExternalProject_Add(libdmodem-host
    SOURCE_DIR ${DMODEM}
    BINARY_DIR ${CMAKE_BINARY_DIR}/host
    CMAKE_ARGS ${LIBDMODEM_ARGS}
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --target dmodem --parallel
    BUILD_BYPRODUCTS ${CMAKE_BINARY_DIR}/host/dmodemd/libdmodem.a
    INSTALL_COMMAND ""
    BUILD_ALWAYS ON
    EXCLUDE_FROM_ALL ON)

# libdmodem for Windows, with D-Modem's toolchain file
ExternalProject_Add(libdmodem-w32
    SOURCE_DIR ${DMODEM}
    BINARY_DIR ${CMAKE_BINARY_DIR}/w32
    # (CFLAGS in the environment, not CMAKE_C_FLAGS: the toolchain file
    # sets the initial flags, and CMAKE_C_FLAGS would replace them;
    # _GNU_SOURCE for CLOCK_MONOTONIC of picolibc)
    CONFIGURE_COMMAND ${CMAKE_COMMAND} -E env CFLAGS=-D_GNU_SOURCE CXXFLAGS=-D_GNU_SOURCE
        ${CMAKE_COMMAND} -G ${CMAKE_GENERATOR} -S <SOURCE_DIR> -B <BINARY_DIR>
        ${LIBDMODEM_ARGS}
        -DCMAKE_TOOLCHAIN_FILE=${DMODEM}/platforms/windows/clang-retro.cmake
        -DCLANG_RETRO=${CLANG_RETRO} -DCLANG_DOS=${CLANG_RETRO}
        -DCLANG_RETRO_CONFIG=win32-picolibc
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --target dmodem --parallel
    BUILD_BYPRODUCTS ${CMAKE_BINARY_DIR}/w32/dmodemd/libdmodem.a
    INSTALL_COMMAND ""
    BUILD_ALWAYS ON
    EXCLUDE_FROM_ALL ON)

# dmodem-svc.exe: this project again, part "engine"
ExternalProject_Add(engine-build
    SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}
    BINARY_DIR ${CMAKE_BINARY_DIR}/engine
    CMAKE_ARGS -DWD_PART=engine -DWD_OUTPUT_DIR=${CMAKE_BINARY_DIR}
        -DCMAKE_TOOLCHAIN_FILE=${RETRO_TOOLCHAIN}
        -DCLANG_RETRO=${CLANG_RETRO} -DCLANG_RETRO_CONFIG=win32-picolibc
        -DDMODEM=${DMODEM}
        -DWD_LIBDMODEM=${CMAKE_BINARY_DIR}/w32/dmodemd/libdmodem.a
    BUILD_BYPRODUCTS ${CMAKE_BINARY_DIR}/dmodem-svc.exe
    INSTALL_COMMAND ""
    BUILD_ALWAYS ON
    EXCLUDE_FROM_ALL ON
    DEPENDS libdmodem-w32)

# dmodem-svc.exe, then its imports: Windows 98 and 2000
add_custom_target(engine
    COMMAND ${Python3_EXECUTABLE} ${CHECK_IMPORTS} ${CMAKE_BINARY_DIR}/dmodem-svc.exe
    COMMAND ${Python3_EXECUTABLE} ${CHECK_IMPORTS} --nt 5.0 ${CMAKE_BINARY_DIR}/dmodem-svc.exe
    DEPENDS engine-build
    VERBATIM)

# The loopback line of the engine, with libdmodem for this machine
add_library(libdmodem_host STATIC IMPORTED)
set_target_properties(libdmodem_host PROPERTIES
    IMPORTED_LOCATION ${CMAKE_BINARY_DIR}/host/dmodemd/libdmodem.a)
add_dependencies(libdmodem_host libdmodem-host)
find_package(Threads REQUIRED)
add_executable(loopback_test EXCLUDE_FROM_ALL tests/loopback_test.cpp engine/loopback.cpp)
target_include_directories(loopback_test PRIVATE engine tests ${DMODEM}/frontend/dmodemd)
target_compile_options(loopback_test PRIVATE -std=c++17 -O1 -g -Wall -Wextra -Werror)
target_link_libraries(loopback_test PRIVATE libdmodem_host Threads::Threads m)
add_dependencies(loopback_test libdmodem-host)
add_custom_target(engine-test COMMAND loopback_test DEPENDS loopback_test VERBATIM)

# The modem INF files, from the INF of D-Modem
set(DMODEM_INF ${DMODEM}/platforms/windows/winmodem/dmodem.inf)
add_custom_target(inf
    COMMAND ${Python3_EXECUTABLE} tools/make_inf.py ${DMODEM_INF} inf
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    VERBATIM)
add_custom_target(inf-check
    COMMAND ${Python3_EXECUTABLE} tools/make_inf.py ${DMODEM_INF} inf --check
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    VERBATIM)
