# Test suite.
#
# The project ships its own tiny harness (TestHarness.hpp) so the test build has
# no external dependency. Every suite is a separate executable registered with
# CTest, which keeps a crash in one subsystem from hiding the others.

set(SYLPHIE_TEST_SUITES
    CoreTests
    ProtocolTests
    NetworkTests
    GameTests
    ScriptingTests
    LicenseTests
)

# A suite that drives the real ImGui widgets headlessly.
#
# The point of it: the bug it pins down (a std::string buffer handed to ImGui)
# is invisible to a source scan and to any unit test of the string, because the
# failure is that ImGui writes bytes without the string's size changing. The only
# way to see it is to build a frame, type into the widget and read the string.
if(SYLPHIE_BUILD_APP)
    list(APPEND SYLPHIE_TEST_SUITES UITests)
endif()

foreach(suite IN LISTS SYLPHIE_TEST_SUITES)
    set(suite_source "${CMAKE_CURRENT_SOURCE_DIR}/${suite}.cpp")
    if(NOT EXISTS "${suite_source}")
        message(STATUS "sylphie: skipping missing test suite ${suite}")
        continue()
    endif()

    add_executable(${suite} "${suite_source}")
    if(${suite} STREQUAL "UITests")
        target_link_libraries(${suite} PRIVATE Sylphie::UI)
    else()
        target_link_libraries(${suite} PRIVATE Sylphie::Engine)
    endif()
    # The ENet tests build a raw server host of their own, so this suite needs
    # the library and its headers directly, not only the engine's link line.
    if(${suite} STREQUAL "NetworkTests")
        target_link_libraries(${suite} PRIVATE enet)
    endif()
    target_include_directories(${suite} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    # One suite checks that the shipped Lua examples parse. It has to be told
    # where the tree is, since the tests run from build/bin.
    target_compile_definitions(${suite} PRIVATE
        SYLPHIE_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    set_target_properties(${suite} PROPERTIES OUTPUT_NAME "${suite}")

    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${suite} PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()

    add_test(NAME ${suite} COMMAND ${suite})
    set_tests_properties(${suite} PROPERTIES TIMEOUT 180)

    # Sockets and ephemeral ports are shared resources: keep the suites serial.
    set_tests_properties(${suite} PROPERTIES RUN_SERIAL TRUE)
endforeach()

# Engine-only builds do not have the Sylphie GUI target to own deployment, so
# let one test target stage the shared runtime DLL set for all test binaries.
if(WIN32 AND NOT SYLPHIE_BUILD_APP AND TARGET CoreTests)
    sylphie_deploy_windows_runtime(CoreTests)
endif()

# A filter argument turns the harness into a targeted test runner, e.g.
#   ./build/bin/CoreTests Json
