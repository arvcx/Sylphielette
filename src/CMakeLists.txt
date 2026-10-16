sylphie_setup_third_party()

function(sylphie_deploy_windows_runtime target)
    if(WIN32)
        # Compute in the caller's directory scope: this helper is also invoked
        # from tests/CMakeLists.txt, which does not inherit src/ local vars.
        get_filename_component(_compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
        set(_search_dirs "${_compiler_bin}")
        foreach(_prefix IN LISTS CMAKE_PREFIX_PATH)
            list(APPEND _search_dirs "${_prefix}/bin")
        endforeach()
        foreach(_root OPENSSL_ROOT_DIR LUA_ROOT_DIR ZLIB_ROOT)
            if(DEFINED ${_root} AND NOT "${${_root}}" STREQUAL "")
                list(APPEND _search_dirs "${${_root}}/bin")
            endif()
        endforeach()
        list(REMOVE_DUPLICATES _search_dirs)
        string(JOIN "|" _search_dirs_arg ${_search_dirs})
        add_custom_target(${target}_deploy_runtime ALL
            COMMAND "${CMAKE_COMMAND}"
                "-DBINARY=$<TARGET_FILE:${target}>"
                "-DDESTINATION=${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
                "-DSEARCH_DIRS_PIPE=${_search_dirs_arg}"
                "-DMINGW_RUNTIME=${MINGW}"
                -P "${CMAKE_SOURCE_DIR}/cmake/DeployWindowsRuntime.cmake"
            COMMENT "Staging Windows DLL dependencies for ${target}"
            DEPENDS ${target}
            VERBATIM)
    endif()
endfunction()

# ---------------------------------------------------------------------------
# Sylphie Engine
#
# Every subsystem lives in its own directory and is compiled into a single
# engine library. The engine never includes UI headers, which keeps the
# dependency direction described in the architecture rules enforceable.
# ---------------------------------------------------------------------------
file(GLOB_RECURSE SYLPHIE_ENGINE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Core/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Protocol/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Network/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Game/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Bot/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Proxy/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Scripting/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Commands/*.cpp")

add_library(sylphie_engine STATIC ${SYLPHIE_ENGINE_SOURCES})
add_library(Sylphie::Engine ALIAS sylphie_engine)

target_include_directories(sylphie_engine PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/Core"
    "${CMAKE_CURRENT_SOURCE_DIR}/Protocol"
    "${CMAKE_CURRENT_SOURCE_DIR}/Network"
    "${CMAKE_CURRENT_SOURCE_DIR}/Game"
    "${CMAKE_CURRENT_SOURCE_DIR}/Bot"
    "${CMAKE_CURRENT_SOURCE_DIR}/Proxy"
    "${CMAKE_CURRENT_SOURCE_DIR}/Scripting"
    "${CMAKE_CURRENT_SOURCE_DIR}/Commands")

target_link_libraries(sylphie_engine
    PUBLIC
        Lua::Lua
        OpenSSL::SSL
        OpenSSL::Crypto
        Threads::Threads
    PRIVATE
        enet
        ZLIB::ZLIB)

if(WIN32)
    target_link_libraries(sylphie_engine PRIVATE ws2_32 advapi32 crypt32)
endif()
if(MINGW)
    target_link_libraries(sylphie_engine PRIVATE atomic)
endif()

sylphie_set_options(sylphie_engine)
set_target_properties(sylphie_engine PROPERTIES FOLDER "Sylphie/Engine")

# ---------------------------------------------------------------------------
# Sylphie UI
# ---------------------------------------------------------------------------
if(SYLPHIE_BUILD_APP)
    file(GLOB_RECURSE SYLPHIE_UI_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/UI/*.cpp")

    add_library(sylphie_ui STATIC ${SYLPHIE_UI_SOURCES})
    add_library(Sylphie::UI ALIAS sylphie_ui)

    target_include_directories(sylphie_ui PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/UI")

    target_link_libraries(sylphie_ui
        PUBLIC
            Sylphie::Engine
            imgui
        PRIVATE
            glfw)

    target_include_directories(sylphie_ui PRIVATE "${CMAKE_SOURCE_DIR}/third_party/glfw/include")

    sylphie_set_options(sylphie_ui)
    set_target_properties(sylphie_ui PROPERTIES FOLDER "Sylphie/UI")

    # Fonts are looked up at runtime relative to the binary, so they have to sit
    # next to it in the build tree and in an install tree.
    set(SYLPHIE_ASSET_DIR "${CMAKE_SOURCE_DIR}/assets")
    if(EXISTS "${SYLPHIE_ASSET_DIR}/fonts")
        add_custom_target(sylphie_assets ALL
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                    "${SYLPHIE_ASSET_DIR}/fonts"
                    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets/fonts"
            COMMENT "Staging Sylphie fonts"
            VERBATIM)
        add_dependencies(sylphie_ui sylphie_assets)
    endif()

    add_executable(Sylphie WIN32 MACOSX_BUNDLE main.cpp)
    add_executable(Sylphie::App ALIAS Sylphie)

    target_link_libraries(Sylphie PRIVATE Sylphie::UI)
    if(TARGET sylphie_assets)
        add_dependencies(Sylphie sylphie_assets)
    endif()
    sylphie_set_options(Sylphie)
    set_target_properties(Sylphie PROPERTIES FOLDER "Sylphie/App")
    sylphie_deploy_windows_runtime(Sylphie)

    if(UNIX AND NOT APPLE)
        find_package(OpenGL REQUIRED)
        target_link_libraries(Sylphie PRIVATE
            OpenGL::GL
            ${CMAKE_DL_LIBS}
            m)
    endif()
    if(WIN32)
        target_link_libraries(Sylphie PRIVATE opengl32)
    endif()
    if(APPLE)
        target_link_libraries(Sylphie PRIVATE
            "-framework CoreFoundation")
    endif()
endif()
