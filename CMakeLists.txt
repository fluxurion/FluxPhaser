cmake_minimum_required(VERSION 3.24)
project(FluxPhaser VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

# Reuse local FluxSAI _deps sources if available for fast offline/instant configure
set(_FLUXSAI_DEPS "E:/FluxSAI/build/_deps")

# 1. SDL2 (static)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
if(EXISTS "${_FLUXSAI_DEPS}/sdl2-src/CMakeLists.txt")
    set(FETCHCONTENT_SOURCE_DIR_SDL2 "${_FLUXSAI_DEPS}/sdl2-src" CACHE PATH "" FORCE)
endif()
FetchContent_Declare(
    SDL2
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG        release-2.30.10
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(SDL2)

# 2. FreeType (static)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
if(EXISTS "${_FLUXSAI_DEPS}/freetype-src/CMakeLists.txt")
    set(FETCHCONTENT_SOURCE_DIR_FREETYPE "${_FLUXSAI_DEPS}/freetype-src" CACHE PATH "" FORCE)
endif()
FetchContent_Declare(
    freetype
    GIT_REPOSITORY https://github.com/freetype/freetype.git
    GIT_TAG        VER-2-13-3
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(freetype)

list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# 3. nlohmann/json
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
if(EXISTS "${_FLUXSAI_DEPS}/nlohmann_json-src/CMakeLists.txt")
    set(FETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON "${_FLUXSAI_DEPS}/nlohmann_json-src" CACHE PATH "" FORCE)
endif()
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG        v3.11.3
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

# 4. RmlUi 6.0 (static)
set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)
set(RMLUI_TESTS OFF CACHE BOOL "" FORCE)
set(RMLUI_SVG_PLUGIN OFF CACHE BOOL "" FORCE)
set(RMLUI_LOTTIE_PLUGIN OFF CACHE BOOL "" FORCE)
if(EXISTS "${_FLUXSAI_DEPS}/rmlui-src/CMakeLists.txt")
    set(FETCHCONTENT_SOURCE_DIR_RMLUI "${_FLUXSAI_DEPS}/rmlui-src" CACHE PATH "" FORCE)
endif()
FetchContent_Declare(
    RmlUi
    GIT_REPOSITORY https://github.com/mikke89/RmlUi.git
    GIT_TAG        6.0
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(RmlUi)

# 5. MySQL 8.0 C API
set(MYSQL_ROOT "C:/Program Files/MySQL/MySQL Server 8.0" CACHE PATH "Path to MySQL Server 8.0")
if(NOT EXISTS "${MYSQL_ROOT}/include/mysql.h")
    message(FATAL_ERROR "MySQL header not found at ${MYSQL_ROOT}/include/mysql.h. Set -DMYSQL_ROOT=...")
endif()

set(FLUXPHASER_SOURCES
    src/main.cpp
    src/core/I18n.cpp
    src/core/PhaseMetadata.cpp
    src/core/PhasePresets.cpp
    src/core/PhaseSqlGenerator.cpp
    src/core/WorkspaceTools.cpp
    src/ui/PhaserWorkspaceUi.cpp
    src/core/Storage.cpp
    src/db/MySqlClient.cpp
    src/platform/WinPlatform.cpp
    src/ui/AppWindow.cpp
    src/ui/PhaseBackgroundRenderer.cpp
    src/ui/PhaserController.cpp
    assets/fluxphaser.rc
)

set(RMLUI_BACKEND_SOURCES
    "${rmlui_SOURCE_DIR}/Backends/RmlUi_Platform_SDL.cpp"
    "${rmlui_SOURCE_DIR}/Backends/RmlUi_Renderer_GL3.cpp"
)

add_executable(FluxPhaser ${FLUXPHASER_SOURCES} ${RMLUI_BACKEND_SOURCES})

target_include_directories(FluxPhaser PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${rmlui_SOURCE_DIR}/Include"
    "${rmlui_SOURCE_DIR}/Backends"
    "${MYSQL_ROOT}/include"
)

target_compile_definitions(FluxPhaser PRIVATE
    SDL_MAIN_HANDLED
    RMLUI_STATIC_LIB
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _CRT_SECURE_NO_WARNINGS
)

if(MSVC)
    target_compile_options(FluxPhaser PRIVATE /utf-8 /W3)
    target_link_options(FluxPhaser PRIVATE
        $<$<CONFIG:Release>:/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup>
        $<$<CONFIG:RelWithDebInfo>:/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup>
    )
endif()

target_link_libraries(FluxPhaser PRIVATE
    RmlUi::RmlUi
    SDL2::SDL2-static
    freetype
    nlohmann_json::nlohmann_json
    "${MYSQL_ROOT}/lib/libmysql.lib"
    opengl32
    comdlg32
    shell32
    ws2_32
    user32
    gdi32
    imm32
    version
    winmm
    setupapi
    ole32
    oleaut32
    advapi32
)

if(EXISTS "${MYSQL_ROOT}/lib/libmysql.dll")
    add_custom_command(TARGET FluxPhaser POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MYSQL_ROOT}/lib/libmysql.dll"
            "$<TARGET_FILE_DIR:FluxPhaser>/libmysql.dll"
    )
endif()
foreach(_ssl_dll "libssl-3-x64.dll" "libcrypto-3-x64.dll")
    if(EXISTS "${MYSQL_ROOT}/bin/${_ssl_dll}")
        add_custom_command(TARGET FluxPhaser POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MYSQL_ROOT}/bin/${_ssl_dll}"
                "$<TARGET_FILE_DIR:FluxPhaser>/${_ssl_dll}"
        )
    elseif(EXISTS "${MYSQL_ROOT}/lib/${_ssl_dll}")
        add_custom_command(TARGET FluxPhaser POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MYSQL_ROOT}/lib/${_ssl_dll}"
                "$<TARGET_FILE_DIR:FluxPhaser>/${_ssl_dll}"
        )
    endif()
endforeach()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/ui")
    add_custom_command(TARGET FluxPhaser POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/ui"
            "$<TARGET_FILE_DIR:FluxPhaser>/ui"
    )
endif()
