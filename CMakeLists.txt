cmake_minimum_required(VERSION 3.21)

# Out-of-source builds only: never write objects/binaries into the source
# tree. Configure with `cmake -B build` (see the Makefile wrapper).
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "In-source builds are not allowed. Use: cmake -B build")
endif()

project(termage LANGUAGES C)

find_program(TERMAGE_GIT_EXECUTABLE git)
if(TERMAGE_GIT_EXECUTABLE)
    foreach(git_path IN ITEMS HEAD packed-refs refs refs/tags)
        execute_process(
            COMMAND "${TERMAGE_GIT_EXECUTABLE}" rev-parse --git-path "${git_path}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE git_path_output
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE git_path_result
            ERROR_QUIET)
        if(git_path_result EQUAL 0)
            get_filename_component(git_path_absolute "${git_path_output}" ABSOLUTE
                                   BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
            if(EXISTS "${git_path_absolute}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                             "${git_path_absolute}")
            endif()
        endif()
    endforeach()
    execute_process(
        COMMAND "${TERMAGE_GIT_EXECUTABLE}" symbolic-ref --quiet HEAD
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE TERMAGE_GIT_BRANCH_REF
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE TERMAGE_GIT_BRANCH_RESULT
        ERROR_QUIET)
    if(TERMAGE_GIT_BRANCH_RESULT EQUAL 0)
        execute_process(
            COMMAND "${TERMAGE_GIT_EXECUTABLE}" rev-parse --git-path
                    "${TERMAGE_GIT_BRANCH_REF}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE TERMAGE_GIT_BRANCH_PATH
            OUTPUT_STRIP_TRAILING_WHITESPACE
            RESULT_VARIABLE TERMAGE_GIT_BRANCH_PATH_RESULT
            ERROR_QUIET)
        if(TERMAGE_GIT_BRANCH_PATH_RESULT EQUAL 0)
            get_filename_component(TERMAGE_GIT_BRANCH_PATH_ABSOLUTE
                                   "${TERMAGE_GIT_BRANCH_PATH}" ABSOLUTE
                                   BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
            if(EXISTS "${TERMAGE_GIT_BRANCH_PATH_ABSOLUTE}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                             "${TERMAGE_GIT_BRANCH_PATH_ABSOLUTE}")
            endif()
        endif()
    endif()
endif()

execute_process(
    COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/scripts/version.sh" full
    OUTPUT_VARIABLE TERMAGE_VERSION
    OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE TERMAGE_VERSION_RESULT)
if(NOT TERMAGE_VERSION_RESULT EQUAL 0)
    message(FATAL_ERROR "Unable to derive the Termage version from Git")
endif()
execute_process(
    COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/scripts/version.sh" numeric
    OUTPUT_VARIABLE TERMAGE_VERSION_NUMERIC
    OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE TERMAGE_VERSION_NUMERIC_RESULT)
if(NOT TERMAGE_VERSION_NUMERIC_RESULT EQUAL 0)
    message(FATAL_ERROR "Unable to derive the numeric Termage package version")
endif()
foreach(component IN ITEMS major minor patch)
    string(TOUPPER "${component}" component_upper)
    execute_process(
        COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/scripts/version.sh" "${component}"
        OUTPUT_VARIABLE component_value
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE TERMAGE_VERSION_COMPONENT_RESULT)
    if(NOT TERMAGE_VERSION_COMPONENT_RESULT EQUAL 0)
        message(FATAL_ERROR "Unable to derive Termage version component ${component}")
    endif()
    set(TERMAGE_VERSION_${component_upper} "${component_value}")
endforeach()
set(PROJECT_VERSION "${TERMAGE_VERSION_NUMERIC}")
set(CMAKE_PROJECT_VERSION "${TERMAGE_VERSION_NUMERIC}")
set(termage_VERSION "${TERMAGE_VERSION_NUMERIC}")
set(termage_VERSION_MAJOR "${TERMAGE_VERSION_MAJOR}")
set(termage_VERSION_MINOR "${TERMAGE_VERSION_MINOR}")
set(termage_VERSION_PATCH "${TERMAGE_VERSION_PATCH}")
execute_process(
    COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/scripts/version.sh" generate
            c-header "${CMAKE_CURRENT_SOURCE_DIR}/include/termage_version_generated.h"
            "${TERMAGE_VERSION}"
    RESULT_VARIABLE TERMAGE_VERSION_HEADER_RESULT)
if(NOT TERMAGE_VERSION_HEADER_RESULT EQUAL 0)
    message(FATAL_ERROR "Unable to generate the Termage public version header")
endif()

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# The shared-library ABI series is independent from the Git-derived release version.
set(TERMAGE_SOVERSION 2)

option(TERMAGE_BUILD_TESTS "Build unit tests" ON)
option(TERMAGE_FUZZING "Build fuzz targets" OFF)
option(TERMAGE_BUILD_CONFORMANCE "Build pseudo-terminal conformance tests" OFF)
option(TERMAGE_WARNINGS_AS_ERRORS "Treat warnings as errors" ON)
option(TERMAGE_SVG
       "Enable runtime SVG decoding through librsvg/cairo/gobject" OFF)

# Codec selection is deliberately a configure-time decision. The default
# remains a completely self-contained build; the system variants are for
# distributors and applications which already carry hardened codec packages.
set(TERMAGE_JPEG "vendor" CACHE STRING
    "JPEG implementation: vendor or system")
set_property(CACHE TERMAGE_JPEG PROPERTY STRINGS vendor system)
set(TERMAGE_WEBP "vendor" CACHE STRING
    "WebP implementation: vendor or system")
set_property(CACHE TERMAGE_WEBP PROPERTY STRINGS vendor system)

string(TOLOWER "${TERMAGE_JPEG}" TERMAGE_JPEG_BACKEND)
string(TOLOWER "${TERMAGE_WEBP}" TERMAGE_WEBP_BACKEND)

if(NOT TERMAGE_JPEG_BACKEND STREQUAL "vendor" AND
   NOT TERMAGE_JPEG_BACKEND STREQUAL "system")
    message(FATAL_ERROR
        "TERMAGE_JPEG must be 'vendor' or 'system' (got '${TERMAGE_JPEG}')")
endif()

if(NOT TERMAGE_WEBP_BACKEND STREQUAL "vendor" AND
   NOT TERMAGE_WEBP_BACKEND STREQUAL "system")
    message(FATAL_ERROR
        "TERMAGE_WEBP must be 'vendor' or 'system' (got '${TERMAGE_WEBP}')")
endif()

set(TERMAGE_SYSTEM_CODEC_INCLUDE_DIRS)
set(TERMAGE_SYSTEM_CODEC_LIBRARIES)
set(TERMAGE_CODEC_DEFINITIONS)
set(TERMAGE_PKGCONFIG_REQUIRES_PRIVATE)
set(TERMAGE_PKGCONFIG_LIBS_PRIVATE "-lm")
set(TERMAGE_SVG_THREAD_LIBRARIES)

if(TERMAGE_JPEG_BACKEND STREQUAL "system")
    find_package(JPEG QUIET)

    if(NOT JPEG_FOUND)
        message(FATAL_ERROR
            "TERMAGE_JPEG=system requested, but libjpeg was not found. "
            "Install libjpeg-turbo/libjpeg development headers and library, "
            "or use -DTERMAGE_JPEG=vendor.")
    endif()

    # Keep the include path explicit for older FindJPEG modules. Newer CMake
    # versions expose it through JPEG::JPEG, while older ones only populate
    # JPEG_INCLUDE_DIR(S).
    if(JPEG_INCLUDE_DIRS)
        list(APPEND TERMAGE_SYSTEM_CODEC_INCLUDE_DIRS ${JPEG_INCLUDE_DIRS})
    elseif(JPEG_INCLUDE_DIR)
        list(APPEND TERMAGE_SYSTEM_CODEC_INCLUDE_DIRS ${JPEG_INCLUDE_DIR})
    endif()

    if(TARGET JPEG::JPEG)
        list(APPEND TERMAGE_SYSTEM_CODEC_LIBRARIES JPEG::JPEG)
    elseif(JPEG_LIBRARIES)
        list(APPEND TERMAGE_SYSTEM_CODEC_LIBRARIES ${JPEG_LIBRARIES})
    else()
        message(FATAL_ERROR
            "TERMAGE_JPEG=system found libjpeg headers but no linkable "
            "library. Install the libjpeg development package or use "
            "-DTERMAGE_JPEG=vendor.")
    endif()

    list(APPEND TERMAGE_CODEC_DEFINITIONS TERMAGE_CODEC_JPEG_SYSTEM=1)
    list(APPEND TERMAGE_PKGCONFIG_REQUIRES_PRIVATE "libjpeg")
endif()

if(TERMAGE_WEBP_BACKEND STREQUAL "system")
    # libwebp's demux API is a separate link component on many Unix systems;
    # require both pkg-config modules instead of assuming -lwebpdemux is
    # present whenever the decoder is installed.
    find_package(PkgConfig QUIET)

    if(NOT PkgConfig_FOUND OR NOT PKG_CONFIG_EXECUTABLE)
        message(FATAL_ERROR
            "TERMAGE_WEBP=system requested, but pkg-config is unavailable. "
            "Install pkg-config plus libwebp/libwebpdemux development files, "
            "or use -DTERMAGE_WEBP=vendor.")
    endif()

    pkg_check_modules(TERMAGE_WEBP_SYSTEM QUIET IMPORTED_TARGET
                      libwebp>=1.2 libwebpdemux>=1.2)

    if(NOT TERMAGE_WEBP_SYSTEM_FOUND)
        message(FATAL_ERROR
            "TERMAGE_WEBP=system requested, but pkg-config could not find "
            "libwebp >= 1.2 and libwebpdemux >= 1.2. Install both development "
            "packages or use -DTERMAGE_WEBP=vendor.")
    endif()

    # IMPORTED_TARGET carries these paths transitively for normal targets, but
    # retaining the pkg-config result here also covers older CMake generators
    # and makes the system header search path visible to every internal shim.
    if(TERMAGE_WEBP_SYSTEM_INCLUDE_DIRS)
        list(APPEND TERMAGE_SYSTEM_CODEC_INCLUDE_DIRS
             ${TERMAGE_WEBP_SYSTEM_INCLUDE_DIRS})
    endif()

    list(APPEND TERMAGE_SYSTEM_CODEC_LIBRARIES PkgConfig::TERMAGE_WEBP_SYSTEM)
    list(APPEND TERMAGE_CODEC_DEFINITIONS TERMAGE_CODEC_WEBP_SYSTEM=1)
    list(APPEND TERMAGE_PKGCONFIG_REQUIRES_PRIVATE
         "libwebp >= 1.2" "libwebpdemux >= 1.2")
endif()

message(STATUS "termage JPEG backend: ${TERMAGE_JPEG_BACKEND}")
message(STATUS "termage WebP backend: ${TERMAGE_WEBP_BACKEND}")
message(STATUS "termage SVG runtime: ${TERMAGE_SVG}")

if(TERMAGE_SVG)
    list(APPEND TERMAGE_CODEC_DEFINITIONS TERMAGE_CODEC_SVG=1)

    find_package(Threads REQUIRED)
    list(APPEND TERMAGE_SVG_THREAD_LIBRARIES Threads::Threads)
    if(CMAKE_THREAD_LIBS_INIT)
        list(APPEND TERMAGE_PKGCONFIG_LIBS_PRIVATE
             "${CMAKE_THREAD_LIBS_INIT}")
    endif()

    # Only the platform dynamic-loader shim is linked. librsvg, cairo, and
    # gobject are discovered by src/codec/svg.c at runtime, never at link
    # time, so TERMAGE_SVG does not add their development packages here.
    if(CMAKE_DL_LIBS)
        foreach(termage_dl_lib IN LISTS CMAKE_DL_LIBS)
            if(termage_dl_lib MATCHES "^-l")
                list(APPEND TERMAGE_PKGCONFIG_LIBS_PRIVATE
                     "${termage_dl_lib}")
            else()
                list(APPEND TERMAGE_PKGCONFIG_LIBS_PRIVATE
                     "-l${termage_dl_lib}")
            endif()
        endforeach()
    endif()
endif()

string(JOIN " " TERMAGE_PKGCONFIG_LIBS_PRIVATE_TEXT
       ${TERMAGE_PKGCONFIG_LIBS_PRIVATE})
if(TERMAGE_PKGCONFIG_REQUIRES_PRIVATE)
    string(JOIN " " TERMAGE_PKGCONFIG_REQUIRES_PRIVATE_TEXT
           ${TERMAGE_PKGCONFIG_REQUIRES_PRIVATE})
else()
    set(TERMAGE_PKGCONFIG_REQUIRES_PRIVATE_TEXT "")
endif()

file(GLOB_RECURSE TERMAGE_SOURCES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c")

# Vendor sources compile without -Werror / strict warnings. Listed
# explicitly for determinism (keep in sync with vendor/webp/SOURCELIST.md).
# libwebp decode/demux subset;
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
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/miniz/miniz.c")

if(TERMAGE_JPEG_BACKEND STREQUAL "vendor")
    list(APPEND TERMAGE_VENDOR_SOURCES
         "${CMAKE_CURRENT_SOURCE_DIR}/vendor/jpeg/stb_image_impl.c")
endif()

if(TERMAGE_WEBP_BACKEND STREQUAL "vendor")
    list(APPEND TERMAGE_VENDOR_SOURCES ${TERMAGE_WEBP_SOURCES})
endif()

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
            ${TERMAGE_PRIVATE_INCLUDE_DIRS}
            ${TERMAGE_SYSTEM_CODEC_INCLUDE_DIRS})
    if(TERMAGE_CODEC_DEFINITIONS)
        target_compile_definitions(${target_name} PRIVATE
            ${TERMAGE_CODEC_DEFINITIONS})
    endif()
    if(TERMAGE_SYSTEM_CODEC_LIBRARIES)
        target_link_libraries(${target_name} PRIVATE
            ${TERMAGE_SYSTEM_CODEC_LIBRARIES})
    endif()
    if(TERMAGE_SVG AND CMAKE_DL_LIBS)
        target_link_libraries(${target_name} PRIVATE ${CMAKE_DL_LIBS})
    endif()
    if(TERMAGE_SVG_THREAD_LIBRARIES)
        target_link_libraries(${target_name} PRIVATE
            ${TERMAGE_SVG_THREAD_LIBRARIES})
    endif()
    # The vendored stb_image and several in-tree paths use libm. Link it into
    # the library targets themselves so shared consumers do not need to add a
    # dependency that is intentionally private in termage.pc.
    target_link_libraries(${target_name} PRIVATE m)
    termage_apply_warnings(${target_name})
    set_target_properties(${target_name} PROPERTIES
        OUTPUT_NAME termage
        C_STANDARD 23
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF)
endfunction()

add_library(termage_static STATIC ${TERMAGE_SOURCES} ${TERMAGE_VENDOR_SOURCES})
termage_configure_lib(termage_static)

add_library(termage_shared SHARED ${TERMAGE_SOURCES} ${TERMAGE_VENDOR_SOURCES})
termage_configure_lib(termage_shared)
set_target_properties(termage_shared PROPERTIES
    VERSION ${TERMAGE_VERSION_MAJOR}.${TERMAGE_VERSION_MINOR}.${TERMAGE_VERSION_PATCH}
    SOVERSION ${TERMAGE_SOVERSION})

# Keep implementation and vendored codec symbols private in the shared ABI.
# The static library intentionally remains unversion-scripted so amalgamation
# and static consumers retain their normal link semantics.
if(UNIX AND NOT APPLE)
    target_link_options(termage_shared PRIVATE
        "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/cmake/termage.map")
elseif(APPLE)
    target_link_options(termage_shared PRIVATE
        "LINKER:-exported_symbols_list,${CMAKE_CURRENT_SOURCE_DIR}/cmake/termage.exports")
endif()

if(TERMAGE_VENDOR_SOURCES)
    set_source_files_properties(${TERMAGE_VENDOR_SOURCES}
        PROPERTIES COMPILE_OPTIONS "-Wno-error;-Wno-conversion;-Wno-shadow")
endif()

# Compile libwebp with HAVE_CONFIG_H so cpu.h picks up the vendored
# config.h, which undefines WEBP_HAVE_SSE2/SSE41/NEON and WEBP_USE_THREAD.
# This keeps SIMD (and threading) disabled; do NOT apply to miniz/stb_image.
if(TERMAGE_WEBP_BACKEND STREQUAL "vendor")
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
install(FILES "${TERMAGE_PUBLIC_INCLUDE_DIR}/termage_version.h"
              "${TERMAGE_PUBLIC_INCLUDE_DIR}/termage_version_generated.h"
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/bindings/cpp/include/termage"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
        FILES_MATCHING PATTERN "*.hpp")

set(TERMAGE_LICENSE_DIR "${CMAKE_INSTALL_DATADIR}/licenses/termage")
install(FILES LICENSE THIRD_PARTY_LICENSES.txt DESTINATION "${TERMAGE_LICENSE_DIR}")

set(TERMAGE_PC_PREFIX "${CMAKE_INSTALL_PREFIX}")
set(TERMAGE_PC_LIBDIR "${CMAKE_INSTALL_LIBDIR}")
set(TERMAGE_PC_INCLUDEDIR "${CMAKE_INSTALL_INCLUDEDIR}")
if(NOT IS_ABSOLUTE "${CMAKE_INSTALL_LIBDIR}")
    file(RELATIVE_PATH TERMAGE_PC_PREFIX
         "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}/pkgconfig"
         "${CMAKE_INSTALL_PREFIX}")
    set(TERMAGE_PC_PREFIX "\${pcfiledir}/${TERMAGE_PC_PREFIX}")
    set(TERMAGE_PC_LIBDIR "\${pcfiledir}/..")
endif()
if(NOT IS_ABSOLUTE "${CMAKE_INSTALL_INCLUDEDIR}")
    set(TERMAGE_PC_INCLUDEDIR "\${prefix}/${CMAKE_INSTALL_INCLUDEDIR}")
endif()

# Relative library directories make the .pc file relocatable through pcfiledir.
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/pkgconfig/termage.pc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/termage.pc"
    @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/termage.pc"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")

if(TERMAGE_BUILD_TESTS OR TERMAGE_FUZZING OR TERMAGE_BUILD_CONFORMANCE)
    if(TERMAGE_BUILD_TESTS)
        enable_testing()
        add_test(NAME termage-version-resolver
                 COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/scripts/test-version.sh")
    endif()
    add_subdirectory(tests)
endif()

# Optional timing harness for detection fast paths.
add_executable(probecap "${CMAKE_CURRENT_SOURCE_DIR}/tools/probecap.c")
target_link_libraries(probecap PRIVATE termage_static m)
if(TERMAGE_SYSTEM_CODEC_LIBRARIES)
    target_link_libraries(probecap PRIVATE ${TERMAGE_SYSTEM_CODEC_LIBRARIES})
endif()
target_include_directories(probecap PRIVATE
    ${TERMAGE_PRIVATE_INCLUDE_DIRS})
termage_apply_warnings(probecap)
set_target_properties(probecap PROPERTIES
    C_STANDARD 17
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools")

add_executable(bench_detect "${CMAKE_CURRENT_SOURCE_DIR}/tools/bench-detect.c")
target_link_libraries(bench_detect PRIVATE termage_static m)
if(TERMAGE_SYSTEM_CODEC_LIBRARIES)
    target_link_libraries(bench_detect PRIVATE ${TERMAGE_SYSTEM_CODEC_LIBRARIES})
endif()
target_include_directories(bench_detect PRIVATE
    ${TERMAGE_PRIVATE_INCLUDE_DIRS})
termage_apply_warnings(bench_detect)
set_target_properties(bench_detect PROPERTIES
    C_STANDARD 17
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools")
