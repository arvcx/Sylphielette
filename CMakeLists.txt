cmake_minimum_required(VERSION 3.22)

project(Sylphie
    VERSION 0.1.0
    DESCRIPTION "Native all-in-one Growtopia automation and network tooling suite"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(SYLPHIE_BUILD_APP "Build the Sylphie desktop application" ON)
option(SYLPHIE_BUILD_TESTS "Build the Sylphie test suite" ON)
option(SYLPHIE_ENABLE_WARNINGS "Enable strict compiler warnings" ON)
option(SYLPHIE_USE_SYSTEM_DEPS "Prefer system libraries over vendored third_party sources" OFF)
option(SYLPHIE_WERROR "Treat warnings as errors" OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(SylphieCompilerOptions)
include(SylphieThirdParty)
include(SylphieTargets)

add_subdirectory(src)
if(SYLPHIE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

message(STATUS "")
message(STATUS "Sylphie ${PROJECT_VERSION}")
message(STATUS "  build type      : ${CMAKE_BUILD_TYPE}")
message(STATUS "  application     : ${SYLPHIE_BUILD_APP}")
message(STATUS "  tests           : ${SYLPHIE_BUILD_TESTS}")
message(STATUS "")
