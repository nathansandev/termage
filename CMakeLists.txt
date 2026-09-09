cmake_minimum_required(VERSION 3.16)

# Out-of-source builds only: never write objects/binaries into the source
# tree. Configure with `cmake -B build` (see the Makefile wrapper).
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "In-source builds are not allowed. Use: cmake -B build")
endif()

project(termage VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Keep the shared-object version in lockstep with project(VERSION …).
set(TERMAGE_SOVERSION ${PROJECT_VERSION_MAJOR})

option(TERMAGE_BUILD_TESTS "Build unit tests" ON)
option(TERMAGE_FUZZING "Build fuzz targets" OFF)
option(TERMAGE_WARNINGS_AS_ERRORS "Treat warnings as errors" ON)

file(GLOB_RECURSE TERMAGE_SOURCES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c")

# Vendor sources compile without -Werror / strict warnings. Listed
# explicitly for determinism. libwebp decode/demux subset;
# SIMD stays disabled: the vendored config.h undefines WEBP_HAVE_SSE2 etc.,
# and the webp sources are compiled with -DHAVE_CONFIG_H so cpu.h honors it.
set(TERMAGE_WEBP_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dec/alpha_dec.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dec/buffer_dec.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dec/frame_dec.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dec/idec_dec.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dec/io_dec.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dec/quant_dec.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dec/tree_dec.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dec/vp8_dec.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dec/vp8l_dec.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dec/webp_dec.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dsp/alpha_processing.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dsp/cpu.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dsp/dec.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dsp/dec_clip_tables.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dsp/filters.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dsp/lossless.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dsp/rescaler.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dsp/upsampling.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/dsp/yuv.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/utils/bit_reader_utils.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/utils/color_cache_utils.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/utils/filters_utils.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/utils/huffman_utils.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/utils/palette.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/utils/quant_levels_dec_utils.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/utils/random_utils.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/utils/rescaler_utils.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/utils/thread_utils.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/utils/utils.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/demux/anim_decode.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp/src/demux/demux.c")

set(TERMAGE_VENDOR_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/miniz/miniz.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/jpeg/stb_image_impl.c"
    ${TERMAGE_WEBP_SOURCES})

set(TERMAGE_PUBLIC_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")
set(TERMAGE_PRIVATE_INCLUDE_DIRS
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/backends"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/codec"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/detect"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/passthrough"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/miniz"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/jpeg"
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/webp")

set(TERMAGE_BASE_WARNINGS -Wall -Wextra -Wpedantic)
set(TERMAGE_STRICT_WARNINGS -Werror -Wconversion -Wshadow)

function(termage_apply_warnings target_name)
    target_compile_options(${target_name} PRIVATE ${TERMAGE_BASE_WARNINGS})
    if(TERMAGE_WARNINGS_AS_ERRORS)
        target_compile_options(${target_name} PRIVATE ${TERMAGE_STRICT_WARNINGS})
    endif()
endfunction()

function(termage_configure_lib target_name)
    target_include_directories(${target_name}
        PUBLIC
            $<BUILD_INTERFACE:${TERMAGE_PUBLIC_INCLUDE_DIR}>
            $<INSTALL_INTERFACE:include>
        PRIVATE
            ${TERMAGE_PRIVATE_INCLUDE_DIRS})
    termage_apply_warnings(${target_name})
    set_target_properties(${target_name} PROPERTIES
        OUTPUT_NAME termage
        C_STANDARD 17
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF)
endfunction()

add_library(termage_static STATIC ${TERMAGE_SOURCES} ${TERMAGE_VENDOR_SOURCES})
termage_configure_lib(termage_static)

add_library(termage_shared SHARED ${TERMAGE_SOURCES} ${TERMAGE_VENDOR_SOURCES})
termage_configure_lib(termage_shared)
set_target_properties(termage_shared PROPERTIES
    VERSION ${PROJECT_VERSION}
    SOVERSION ${TERMAGE_SOVERSION})

if(TERMAGE_VENDOR_SOURCES)
    set_source_files_properties(${TERMAGE_VENDOR_SOURCES}
        PROPERTIES COMPILE_OPTIONS "-Wno-error;-Wno-conversion;-Wno-shadow")
endif()

# Compile libwebp with HAVE_CONFIG_H so cpu.h picks up the vendored
# config.h, which undefines WEBP_HAVE_SSE2/SSE41/NEON and WEBP_USE_THREAD.
# This keeps SIMD (and threading) disabled; do NOT apply to miniz/stb_image.
if(TERMAGE_WEBP_SOURCES)
    set_source_files_properties(${TERMAGE_WEBP_SOURCES}
        PROPERTIES COMPILE_DEFINITIONS "HAVE_CONFIG_H")
endif()

include(GNUInstallDirs)

install(TARGETS termage_static termage_shared
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES "${TERMAGE_PUBLIC_INCLUDE_DIR}/termage.h"
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

# pkg-config uses ${prefix}/@CMAKE_INSTALL_LIBDIR@ so the file stays
# relocatable: packagers (and `cmake --install --prefix`) only need the
# prefix= line to match the install root. Configure with the intended
# final CMAKE_INSTALL_PREFIX; use DESTDIR for package staging.
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/termage.pc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/termage.pc"
    @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/termage.pc"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")

if(TERMAGE_BUILD_TESTS OR TERMAGE_FUZZING)
    if(TERMAGE_BUILD_TESTS)
        enable_testing()
    endif()
    add_subdirectory(tests)
endif()

# Optional timing harness for detection fast paths.
add_executable(bench_detect "${CMAKE_CURRENT_SOURCE_DIR}/tools/bench-detect.c")
target_link_libraries(bench_detect PRIVATE termage_static m)
target_include_directories(bench_detect PRIVATE
    ${TERMAGE_PRIVATE_INCLUDE_DIRS})
termage_apply_warnings(bench_detect)
set_target_properties(bench_detect PROPERTIES
    C_STANDARD 17
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools")
