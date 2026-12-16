cmake_minimum_required(VERSION 3.22)
project(mkds_port C)

# The game assumes 32-bit pointers (structures and files loaded in place).
# - 32-bit Linux test build: one image, the game linked with the platform layer.
# - 64-bit ARM (Switch and AArch64 Linux): the game and DS platform layer form a separate "guest" image built
#   with GCC for AArch64 with 32-bit pointers (tools/build_guest.py), loaded below 4 GiB by the host library.
if (CMAKE_SIZEOF_VOID_P EQUAL 8)
    if (NOT CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
        message(FATAL_ERROR "64-bit builds are for AArch64 only")
    endif()
    set(GUEST_SPLIT ON)
endif()

set(REPO ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(DECOMP ${REPO}/decomp)
set(GEN ${CMAKE_CURRENT_BINARY_DIR}/gen)
set(DECOMP_VERSION eur)
if (CMAKE_SYSTEM_NAME STREQUAL "NintendoSwitch")
    set(SWITCH_BUILD ON)
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

# ------------------------------------------------------------------ decomp sources, prepared for clang
file(GLOB_RECURSE DECOMP_INPUTS CONFIGURE_DEPENDS ${DECOMP}/src/*.c ${DECOMP}/libs/*.c ${DECOMP}/include/*.h
     ${DECOMP}/libs/*.h ${CMAKE_CURRENT_SOURCE_DIR}/compat/include/*.h
     ${DECOMP}/config/${DECOMP_VERSION}/arm9/overlays/*/delinks.txt)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${REPO}/tools/portify.py ${CMAKE_CURRENT_SOURCE_DIR}/exclude.txt)
# An edited decomp source is prepared again (portify.py writes gen/ at configure time).
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${DECOMP_INPUTS})
execute_process(
    COMMAND ${Python3_EXECUTABLE} ${REPO}/tools/portify.py ${DECOMP} ${GEN} ${CMAKE_CURRENT_SOURCE_DIR}/exclude.txt ${DECOMP_VERSION}
    RESULT_VARIABLE PORTIFY_RESULT)
if (NOT PORTIFY_RESULT EQUAL 0)
    message(FATAL_ERROR "tools/portify.py failed")
endif()
file(STRINGS ${GEN}/sources.txt GAME_SOURCES)

file(GLOB_RECURSE DECOMP_INCLUDE_DIRS LIST_DIRECTORIES true ${DECOMP}/libs/*)
list(FILTER DECOMP_INCLUDE_DIRS INCLUDE REGEX "/include$")
list(SORT DECOMP_INCLUDE_DIRS)

if (NOT GUEST_SPLIT)
add_library(game STATIC ${GAME_SOURCES})
target_include_directories(game PRIVATE
    ${GEN}/include
    ${GEN}/msl_include
    ${CMAKE_CURRENT_SOURCE_DIR}/platform/include
    )
target_compile_definitions(game PRIVATE version_EUR)
target_compile_options(game PRIVATE
    -std=gnu11
    -include ${CMAKE_CURRENT_SOURCE_DIR}/compat/port_prefix.h
    -O2
    -fno-strict-aliasing   # the game type-puns freely
    -fwrapv                # and relies on wrapping arithmetic
    -fcommon               # tentative definitions shared between files, as CodeWarrior allows
    -fshort-wchar          # wchar_t is 16 bits on the DS
    -Dconst=               # constant data is RAM on the DS and the game patches some of it: keep it writable
    -fno-zero-initialized-in-bss # keep data in definition order: some tables run on into the next definition
    -ffunction-sections
    -w)
# Plain char: unsigned in game code, signed in the libraries (tools/project.py).
foreach(SRC ${GAME_SOURCES})
    if (SRC MATCHES "/src/libs/")
        set_source_files_properties(${SRC} PROPERTIES COMPILE_OPTIONS -fsigned-char)
    else()
        set_source_files_properties(${SRC} PROPERTIES COMPILE_OPTIONS -funsigned-char)
    endif()
endforeach()
endif()

# ------------------------------------------------------------------ platform layer
set(P ${CMAKE_CURRENT_SOURCE_DIR}/platform)
# Renderers: they work from frame snapshots, in the app process.
set(RENDER_SOURCES ${P}/gpu2d.c ${P}/tex.c ${P}/soft3d.c ${P}/hostside/memory.c)
option(HOST_GL "Host test build: render with OpenGL ES (EGL, Mesa)" OFF)
option(HOST_IPC "Host test build (32-bit): also build the two-process variant (mkds_server, mkds_ipc)" OFF)
file(GLOB GL_SOURCES CONFIGURE_DEPENDS ${P}/gl/*.c)
file(GLOB HOST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/host/*.c)

if (GUEST_SPLIT)
    # The game side: the guest image, its loader and the host side of the system services.
    set(GUEST_DIR ${CMAKE_CURRENT_BINARY_DIR}/guest)
    if (SWITCH_BUILD)
        string(REGEX REPLACE "gcc$" "" GUEST_TOOLCHAIN "${CMAKE_C_COMPILER}")
        set(GUEST_LINKER aarch64elf32)
    else()
        set(GUEST_TOOLCHAIN aarch64-linux-gnu-)
        set(GUEST_LINKER aarch64linux32)
    endif()
    set(GUEST_CROSS "${GUEST_TOOLCHAIN}" CACHE STRING "Prefix of the GCC cross toolchain for the guest image")
    add_custom_target(guest_image ALL
        COMMAND ${Python3_EXECUTABLE} ${REPO}/tools/build_guest.py ${GEN} ${GUEST_DIR} ${GUEST_CROSS} ${GUEST_LINKER}
        BYPRODUCTS ${GUEST_DIR}/guest.elf
        COMMENT "Building the guest image (game, 32-bit pointers)")
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/guest_image.S
        ".section .rodata\n.balign 64\n.globl guest_image_start\nguest_image_start:\n"
        ".incbin \"${GUEST_DIR}/guest.elf\"\n.globl guest_image_end\nguest_image_end:\n"
        ".section .note.GNU-stack,\"\",%progbits\n")
    set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/guest_image.S PROPERTIES
        OBJECT_DEPENDS ${GUEST_DIR}/guest.elf)
    enable_language(ASM)
    set(GAME_SIDE_SOURCES ${P}/hostside/memory.c ${P}/hostside/hostapi_impl.c ${P}/hostside/online.c ${P}/hostside/bridge.c
        ${CMAKE_CURRENT_BINARY_DIR}/guest_image.S)
    if (SWITCH_BUILD)
        list(REMOVE_ITEM GAME_SIDE_SOURCES ${P}/hostside/online.c)
        foreach(player IN ITEMS 2 3 4)
            set(LOCAL_GUEST_DIR ${CMAKE_CURRENT_BINARY_DIR}/guest-player${player})
            set(LOCAL_GUEST_ASM ${CMAKE_CURRENT_BINARY_DIR}/guest_player${player}.S)
            add_custom_target(guest_player${player}_image
                COMMAND ${Python3_EXECUTABLE} ${REPO}/tools/build_guest.py ${GEN} ${LOCAL_GUEST_DIR} ${GUEST_CROSS} ${GUEST_LINKER} ${player}
                BYPRODUCTS ${LOCAL_GUEST_DIR}/guest.elf
                DEPENDS guest_image
                COMMENT "Building local player ${player}'s game image")
            file(WRITE ${LOCAL_GUEST_ASM}
                ".section .rodata\n.balign 64\n.globl guest_player${player}_image_start\nguest_player${player}_image_start:\n"
                ".incbin \"${LOCAL_GUEST_DIR}/guest.elf\"\n.globl guest_player${player}_image_end\nguest_player${player}_image_end:\n"
                ".section .note.GNU-stack,\"\",%progbits\n")
            set_source_files_properties(${LOCAL_GUEST_ASM} PROPERTIES OBJECT_DEPENDS ${LOCAL_GUEST_DIR}/guest.elf)
            list(APPEND GAME_SIDE_SOURCES ${LOCAL_GUEST_ASM})
        endforeach()
    endif()
else()
    # One image: the game and the whole platform layer.
    file(GLOB GAME_SIDE_SOURCES CONFIGURE_DEPENDS ${P}/*.c ${P}/hostside/*.c)
    list(REMOVE_ITEM GAME_SIDE_SOURCES ${P}/hostside/bridge.c)
endif()

function(port_target T)
    target_include_directories(${T} PRIVATE ${GEN}/include ${P}/include ${P} ${P}/gl ${CMAKE_CURRENT_SOURCE_DIR}/guest)
    target_compile_definitions(${T} PRIVATE version_EUR)
    target_compile_options(${T} PRIVATE -O2 -fno-strict-aliasing -fwrapv -Wall -Wno-unused-function
        $<$<COMPILE_LANGUAGE:C>:-std=gnu11>)
    # The game writes to some of its constant data (pointers patched into tables): no read-only relocations.
    target_link_options(${T} PRIVATE -Wl,--no-undefined -Wl,-z,norelro)
endfunction()

function(port_link_game T)
    if (GUEST_SPLIT)
        add_dependencies(${T} guest_image)
    else()
        target_link_libraries(${T} PRIVATE -Wl,--whole-archive game -Wl,--no-whole-archive)
    endif()
endfunction()

if (SWITCH_BUILD)
    find_package(SDL2 CONFIG REQUIRED)
    find_package(OpenGL CONFIG REQUIRED)
    find_package(freetype CONFIG REQUIRED)
    option(MKDS_PROFILE "Log Switch frame timing" OFF)
    set(SRC ${GAME_SIDE_SOURCES} ${RENDER_SOURCES} ${GL_SOURCES}
        ${P}/switch/main.c ${P}/switch/low_memory.c ${P}/switch/offline.c
        ${P}/switch/lan.c ${P}/switch/options.c ${P}/switch/overlay.c ${P}/switch/controls.c
        ${P}/switch/mods.c ${P}/switch/vcdiff.c)
    list(REMOVE_ITEM SRC ${P}/soft3d.c)
    list(REMOVE_DUPLICATES SRC)
    set(SWITCH_TARGET MKDS_RE_NX)
    add_executable(${SWITCH_TARGET} ${SRC})
    set(PLAYER2_DS_BASE 0x30000000u)
    set(PLAYER3_DS_BASE 0x60000000u)
    set(PLAYER4_DS_BASE 0x70000000u)
    set(PLAYER2_VRAM_BASE 0x0d000000u)
    set(PLAYER3_VRAM_BASE 0x0e000000u)
    set(PLAYER4_VRAM_BASE 0x0f000000u)
    foreach(player IN ITEMS 2 3 4)
        set(video switch_player${player}_video)
        add_library(${video} OBJECT ${P}/hostside/memory.c ${P}/gpu2d.c ${P}/gl/gl3d.c ${P}/gl/present.c)
        target_compile_definitions(${video} PRIVATE PORT_DS_BASE=${PLAYER${player}_DS_BASE} PORT_SECOND_VIEW
            PORT_VIEW_PREFIX=player${player}_ PORT_VRAM_BASE=${PLAYER${player}_VRAM_BASE})
        target_compile_options(${video} PRIVATE -include ${P}/switch/local_player_video.h)
        target_link_libraries(${video} PRIVATE GLESv2 OpenGL::EGL)
        port_target(${video})
        target_link_libraries(${SWITCH_TARGET} PRIVATE ${video})
        add_dependencies(${SWITCH_TARGET} guest_player${player}_image)
        if (MKDS_PROFILE)
            target_compile_definitions(${video} PRIVATE MKDS_PROFILE)
        endif()
    endforeach()
    target_link_libraries(${SWITCH_TARGET} PRIVATE SDL2::SDL2 GLESv2 OpenGL::EGL freetype lzma z stdc++ m)
    if (MKDS_PROFILE)
        target_compile_definitions(${SWITCH_TARGET} PRIVATE MKDS_PROFILE)
    endif()
    port_target(${SWITCH_TARGET})
    port_link_game(${SWITCH_TARGET})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${P}/switch/version.txt")
    file(STRINGS "${P}/switch/version.txt" MKDS_VERSION LIMIT_COUNT 1)
    target_compile_definitions(${SWITCH_TARGET} PRIVATE MKDS_NRO_NAME="MKDS_RE_NX-${MKDS_VERSION}.nro")
    nx_generate_nacp(${SWITCH_TARGET}.nacp NAME "MKDS_RE_NX" AUTHOR "xFlippy" VERSION "${MKDS_VERSION}")
    set(MKDS_SWITCH_ICON "" CACHE FILEPATH "Local 256x256 JPEG for the hbmenu icon")
    if (MKDS_SWITCH_ICON)
        nx_create_nro(${SWITCH_TARGET} NACP ${SWITCH_TARGET}.nacp ICON "${MKDS_SWITCH_ICON}")
    else()
        nx_create_nro(${SWITCH_TARGET} NACP ${SWITCH_TARGET}.nacp)
    endif()
else()
    # Headless test build for Linux (i386, or AArch64 with the guest image in process).
    set(SRC ${GAME_SIDE_SOURCES} ${RENDER_SOURCES} ${HOST_SOURCES})
    if (HOST_GL)
        list(APPEND SRC ${GL_SOURCES})
    endif()
    list(REMOVE_DUPLICATES SRC)
    add_executable(mkds ${SRC})
    target_link_libraries(mkds PRIVATE pthread m)
    target_link_options(mkds PRIVATE -Wl,-z,now)
    if (HOST_GL)
        target_compile_definitions(mkds PRIVATE HOST_GL)
        target_link_libraries(mkds PRIVATE EGL GLESv2)
    endif()
    port_target(mkds)
    port_link_game(mkds)
    if (HOST_IPC)
        set(SRC ${GAME_SIDE_SOURCES} ${P}/ipc/server.c)
        list(REMOVE_DUPLICATES SRC)
        add_executable(mkds_server ${SRC})
        target_link_libraries(mkds_server PRIVATE pthread m)
        target_link_options(mkds_server PRIVATE -Wl,-z,now)
        port_target(mkds_server)
        port_link_game(mkds_server)
        add_executable(mkds_ipc ${RENDER_SOURCES} ${HOST_SOURCES} ${P}/ipc/client.c)
        target_compile_definitions(mkds_ipc PRIVATE PORT_IPC)
        target_link_libraries(mkds_ipc PRIVATE pthread m)
        port_target(mkds_ipc)
    endif()
endif()
