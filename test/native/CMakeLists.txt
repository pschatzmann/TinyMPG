# Desktop-only test suite: see docs/testing.md. Explicit list rather than a
# glob, same rationale as TinyH264's test/native/CMakeLists.txt: a glob
# silently misses newly-added test files without a manual re-configure.
set(TINYMPG_TESTS
    test_bitreader
    test_tables
    test_headers
    test_decode_iframe
    test_decode_pframe
    test_decode_bframe
    test_alloc_failure
    test_encode_iframe
    test_decode_resumed_input
)

foreach(test_name ${TINYMPG_TESTS})
    add_executable(${test_name} ${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE TinyMPG)
    add_test(NAME ${test_name} COMMAND ${test_name})
    # Every test reads its assets via relative paths (e.g. "assets/foo.m1v"),
    # so it must run with test/native/ as the working directory regardless
    # of where the build tree actually lives.
    set_tests_properties(${test_name} PROPERTIES
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
endforeach()
