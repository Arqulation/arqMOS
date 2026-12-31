cmake_minimum_required(VERSION 3.13)
project(arqMOS C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
add_compile_options(-Wall -Wextra -Wno-unused-parameter)

set(CORE_SOURCES
	src/w65c02.c
	src/supervision/supervision.c
	src/gamate/gamate.c
	src/gamate/ay8910.c
	src/gameking/gameking.c
	src/creativision/creativision.c
	src/apple2/apple2.c
	src/apple2/apple2gs.c
	src/apple2/gsdisk.c
	src/apple2/a2disk.c
	src/acorn/acorntape.c
	src/bbc/bbc.c
	src/electron/electron.c
)

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^arm" AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
	include(CheckCSourceCompiles)
	check_c_source_compiles("#if !defined(__ARM_ARCH) || __ARM_ARCH < 7 || __ARM_ARCH_PROFILE == 'M'
#error not ARMv7-A or later
#endif
int main(void) { return 0; }" ARQ_MOS_THUMB2)
	# Thumb-2's smaller machine code improves i-cache locality and cuts the binary's size by about 20%
	if(ARQ_MOS_THUMB2)
		add_compile_options(-mthumb)
		add_link_options(-mthumb)
	endif()
endif()

# Arqulators, from the arqulators submodule (git submodule update --init): libretro.h and the libretro core's
# options, RetroArch's archive reading, and the app.
if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/arqulators/CMakeLists.txt)
	message(FATAL_ERROR "arqMOS builds with the arqulators submodule: git submodule update --init")
endif()
add_subdirectory(arqulators)

add_library(arq_mos STATIC ${CORE_SOURCES})
target_include_directories(arq_mos PUBLIC src)
target_link_libraries(arq_mos PUBLIC arqulators-common arqulators-m6502 arqulators-w65816 arqulators-m6522 arqulators-ay8910 arqulators-sn76489 arqulators-tms9918 arqulators-mc6845 arqulators-floppy arqulators-tapes ZLIB::ZLIB m)
target_compile_options(arq_mos PRIVATE -O3 -falign-functions=64)
# The machines' parts call each other every cycle: let the compiler inline across their files
include(CheckIPOSupported)
check_ipo_supported(RESULT ipo)
if(ipo)
	set_property(TARGET arq_mos PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
endif()

# Headless runner for games and test ROMs
add_executable(mosrun tests/mosrun.c)
target_link_libraries(mosrun arq_mos m)
add_executable(gkrun tests/gkrun.c)
target_link_libraries(gkrun arq_mos m)
add_executable(a2run tests/a2run.c)
target_link_libraries(a2run arq_mos m)
add_executable(gsrun tests/gsrun.c)
target_link_libraries(gsrun arq_mos m)
add_executable(bbcrun tests/bbcrun.c)
target_link_libraries(bbcrun arq_mos m)
add_executable(electronrun tests/electronrun.c)
target_link_libraries(electronrun arq_mos m)

# The version, as app.cmake has it
file(STRINGS app.cmake ARQ_MOS_VERSION REGEX "^set\\(APP_VERSION ")
string(REGEX REPLACE "^set\\(APP_VERSION (.*)\\)$" "\\1" ARQ_MOS_VERSION "${ARQ_MOS_VERSION}")
set_source_files_properties(libretro/libretro.c PROPERTIES COMPILE_DEFINITIONS "ARQ_MOS_VERSION=\"${ARQ_MOS_VERSION}\"")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS app.cmake)

# The libretro core, with Arqulators' libretro pieces (core options) and RetroArch's archive reading for
# games in a .zip or .7z (arqulators-archive)
add_library(arq_mos_libretro SHARED libretro/libretro.c libretro/apple2core.c libretro/bbccore.c libretro/oskline.c libretro/roms.c)
if(ANDROID)
	set_target_properties(arq_mos_libretro PROPERTIES OUTPUT_NAME arq_mos_libretro_android)
endif()
target_link_libraries(arq_mos_libretro arq_mos arqulators-disks arqulators-libretro arqulators-archive ZLIB::ZLIB m)
set_target_properties(arq_mos_libretro PROPERTIES PREFIX "")
target_link_options(arq_mos_libretro PRIVATE -Wl,--version-script=${ARQULATORS_LINK_SCRIPT} -Wl,--no-undefined)

# arq_mos, the standalone app: Arqulators' (arqulators/app) with the core linked in, named by app.cmake
option(ARQ_MOS_APP "Build arq_mos, the standalone SDL2 app" OFF)
if(ARQ_MOS_APP)
	arqulators_app(arq_mos-app DESCRIPTOR ${CMAKE_CURRENT_SOURCE_DIR}/app.cmake
		SOURCES libretro/libretro.c libretro/apple2core.c libretro/bbccore.c libretro/oskline.c libretro/roms.c app/hooks.c INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/libretro
		LIBS arq_mos arqulators-disks arqulators-libretro)
endif()

# Drives the libretro core like a frontend and checks save states replay exactly
add_executable(coretest tests/coretest.c)
target_include_directories(coretest PRIVATE arqulators/libretro)
target_link_libraries(coretest ZLIB::ZLIB dl)
