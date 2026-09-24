if(TERMAGE_BUILD_TESTS)
    file(GLOB TERMAGE_UNIT_TESTS CONFIGURE_DEPENDS
         "${CMAKE_CURRENT_SOURCE_DIR}/unit/test_*.c")

    foreach(test_src ${TERMAGE_UNIT_TESTS})
        get_filename_component(test_name "${test_src}" NAME_WE)
        add_executable(${test_name} "${test_src}")
        target_link_libraries(${test_name} PRIVATE termage_static m)
        if(TERMAGE_SYSTEM_CODEC_LIBRARIES)
            target_link_libraries(${test_name} PRIVATE
                ${TERMAGE_SYSTEM_CODEC_LIBRARIES})
        endif()
        if(TERMAGE_SVG AND CMAKE_DL_LIBS)
            target_link_libraries(${test_name} PRIVATE ${CMAKE_DL_LIBS})
        endif()
        target_include_directories(${test_name} PRIVATE
            "${CMAKE_SOURCE_DIR}/src"
            "${CMAKE_SOURCE_DIR}/src/core")
        termage_apply_warnings(${test_name})
        add_test(NAME ${test_name} COMMAND ${test_name})
        set_tests_properties(${test_name} PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endforeach()

    if(TARGET test_kitty_payload)
        target_include_directories(test_kitty_payload PRIVATE
            "${CMAKE_SOURCE_DIR}/vendor/miniz")
    endif()

    if(TERMAGE_SVG AND TARGET test_svg)
        target_compile_definitions(test_svg PRIVATE TERMAGE_SVG_EXPECT_RUNTIME=1)
        set_tests_properties(test_svg PROPERTIES SKIP_RETURN_CODE 77
                             LABELS "svg")
    endif()

    if(TERMAGE_SVG AND TARGET test_iterm2)
        target_compile_definitions(test_iterm2 PRIVATE
            TERMAGE_SVG_EXPECT_RUNTIME=1)
        set_tests_properties(test_iterm2 PROPERTIES SKIP_RETURN_CODE 77
                             LABELS "svg")
    endif()

    add_executable(test_parity
        "${CMAKE_CURRENT_SOURCE_DIR}/parity/test_parity.c")
    target_link_libraries(test_parity PRIVATE termage_static m)
    if(TERMAGE_SYSTEM_CODEC_LIBRARIES)
        target_link_libraries(test_parity PRIVATE
            ${TERMAGE_SYSTEM_CODEC_LIBRARIES})
    endif()
    target_include_directories(test_parity PRIVATE
        "${CMAKE_SOURCE_DIR}/src"
        "${CMAKE_SOURCE_DIR}/src/core"
        "${CMAKE_SOURCE_DIR}/src/codec")
    termage_apply_warnings(test_parity)
    set_target_properties(test_parity PROPERTIES
        C_STANDARD 23
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/parity")
    add_test(NAME parity_corpus COMMAND test_parity)
    set_tests_properties(parity_corpus PROPERTIES
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        LABELS parity
        SKIP_RETURN_CODE 77)
endif()

if(TERMAGE_BUILD_CONFORMANCE)
    if(NOT TERMAGE_BUILD_TESTS)
        enable_testing()
    endif()

    add_executable(termage_fake_terminal
        "${CMAKE_CURRENT_SOURCE_DIR}/conformance/fake_terminal.c")
    target_link_libraries(termage_fake_terminal PRIVATE termage_static m)
    if(TERMAGE_SYSTEM_CODEC_LIBRARIES)
        target_link_libraries(termage_fake_terminal PRIVATE
            ${TERMAGE_SYSTEM_CODEC_LIBRARIES})
    endif()
    target_include_directories(termage_fake_terminal PRIVATE
        "${CMAKE_SOURCE_DIR}/src"
        "${CMAKE_SOURCE_DIR}/src/core"
        "${CMAKE_SOURCE_DIR}/src/detect")
    termage_apply_warnings(termage_fake_terminal)
    set_target_properties(termage_fake_terminal PROPERTIES
        C_STANDARD 23
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF)

    foreach(profile non-scroller scroller kitty-error kitty-animation
                    kitty-basic-only kitty-forced)
        add_test(NAME conformance_fake_terminal_${profile}
                 COMMAND termage_fake_terminal --profile ${profile})
        set_tests_properties(conformance_fake_terminal_${profile}
            PROPERTIES SKIP_RETURN_CODE 77 LABELS "conformance")
    endforeach()

    add_test(NAME conformance_fake_terminal_protocol_fixtures
             COMMAND termage_fake_terminal --protocol-fixtures)
    set_tests_properties(conformance_fake_terminal_protocol_fixtures
        PROPERTIES LABELS "conformance")
endif()

# ---------------------------------------------------------------------------
# Fuzz targets (harnesses + seed corpora)
#
# TERMAGE_FUZZING=ON (default OFF):
#   - When clang libFuzzer runtime is available: build executables with
#     -fsanitize=fuzzer(+address,undefined) and
#     FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION (standalone main excluded).
#   - Otherwise: compile-only verification — static libraries of the harness
#     sources with the same define so the standalone main is excluded and the
#     build still succeeds on hosts without libclang_rt.fuzzer.
# ---------------------------------------------------------------------------
if(TERMAGE_FUZZING)
    include(CheckCSourceCompiles)

    set(_termage_saved_required_flags "${CMAKE_REQUIRED_FLAGS}")
    set(_termage_saved_required_link_options "${CMAKE_REQUIRED_LINK_OPTIONS}")
    set(CMAKE_REQUIRED_FLAGS "-fsanitize=fuzzer")
    set(CMAKE_REQUIRED_LINK_OPTIONS "-fsanitize=fuzzer")
    check_c_source_compiles("
        #include <stddef.h>
        #include <stdint.h>
        int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
        {
            (void)data;
            (void)size;
            return 0;
        }
    " TERMAGE_HAVE_LIBFUZZER)
    set(CMAKE_REQUIRED_FLAGS "${_termage_saved_required_flags}")
    set(CMAKE_REQUIRED_LINK_OPTIONS "${_termage_saved_required_link_options}")
    unset(_termage_saved_required_flags)
    unset(_termage_saved_required_link_options)

    set(TERMAGE_FUZZ_TARGETS
        fuzz_resp_parser
        fuzz_png
        fuzz_jpeg
        fuzz_webp
        fuzz_gif
        fuzz_safety)

    set(TERMAGE_FUZZ_INCLUDE_DIRS
        "${CMAKE_SOURCE_DIR}/src"
        "${CMAKE_SOURCE_DIR}/src/core"
        "${CMAKE_SOURCE_DIR}/src/codec"
        "${CMAKE_SOURCE_DIR}/src/detect")

    foreach(fuzz_name ${TERMAGE_FUZZ_TARGETS})
        set(fuzz_src "${CMAKE_CURRENT_SOURCE_DIR}/fuzz/${fuzz_name}.c")
        if(NOT EXISTS "${fuzz_src}")
            message(FATAL_ERROR "Fuzz source missing: ${fuzz_src}")
        endif()

        if(TERMAGE_HAVE_LIBFUZZER)
            add_executable(${fuzz_name} "${fuzz_src}")
            target_compile_definitions(${fuzz_name} PRIVATE
                FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION)
            target_compile_options(${fuzz_name} PRIVATE
                -fsanitize=fuzzer,address,undefined
                -fno-omit-frame-pointer)
            target_link_options(${fuzz_name} PRIVATE
                -fsanitize=fuzzer,address,undefined)
            target_link_libraries(${fuzz_name} PRIVATE termage_static m)
            if(TERMAGE_SYSTEM_CODEC_LIBRARIES)
                target_link_libraries(${fuzz_name} PRIVATE
                    ${TERMAGE_SYSTEM_CODEC_LIBRARIES})
            endif()
            set_target_properties(${fuzz_name} PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fuzz")
        else()
            # Compile-only: archive the harness TU (no main, no fuzzer rt).
            add_library(${fuzz_name} STATIC "${fuzz_src}")
            target_compile_definitions(${fuzz_name} PRIVATE
                FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION)
            target_link_libraries(${fuzz_name} PRIVATE termage_static m)
            if(TERMAGE_SYSTEM_CODEC_LIBRARIES)
                target_link_libraries(${fuzz_name} PRIVATE
                    ${TERMAGE_SYSTEM_CODEC_LIBRARIES})
            endif()
            set_target_properties(${fuzz_name} PROPERTIES
                ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/fuzz")
        endif()

        target_include_directories(${fuzz_name} PRIVATE
            ${TERMAGE_FUZZ_INCLUDE_DIRS})
        termage_apply_warnings(${fuzz_name})
        set_target_properties(${fuzz_name} PROPERTIES
            C_STANDARD 23
            C_STANDARD_REQUIRED ON
            C_EXTENSIONS OFF)
    endforeach()

    if(TERMAGE_HAVE_LIBFUZZER)
        message(STATUS
            "TERMAGE_FUZZING=ON: libFuzzer available — building runnable fuzz executables")
    else()
        message(STATUS
            "TERMAGE_FUZZING=ON: libFuzzer runtime not found — compile-only fuzz verification")
    endif()
endif()
