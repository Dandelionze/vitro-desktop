cmake_minimum_required(VERSION 3.25)
project(vitro_native VERSION 0.1.0 LANGUAGES CXX RC)
option(VITRO_DEVELOPMENT "Run without changing installed-app registration or Windows startup" ON)
option(VITRO_ASAN "Build with AddressSanitizer" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: the core starts even if no runtime is installed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo,Release>:Embedded>")
# Target Windows 10+ across the native tree so WM_POINTER* and WM_TOUCH APIs are declared.
add_compile_definitions(WINVER=0x0A00 _WIN32_WINNT=0x0A00)
# Release keeps its symbols (a .pdb beside the .exe, not shipped), so a hang or a crash can be
# read; the optimisations are the same.
if(VITRO_ASAN)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/fsanitize=address>")
    add_link_options("$<$<CONFIG:Release>:/DEBUG;/INCREMENTAL:NO;/OPT:NOICF>")
else()
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/guard:cf>")
    add_link_options(/GUARD:CF /CETCOMPAT "$<$<CONFIG:Release>:/DEBUG;/OPT:REF;/OPT:ICF>")
endif()

# spdlog writes the logs of Vitro.exe (native/logging sets them up).
include(FetchContent)
set(_vitro_spdlog_init_url "https://github.com/gabime/spdlog/archive/refs/tags/v1.17.0.zip")
if(DEFINED ENV{VITRO_SPDLOG_URL} AND NOT "$ENV{VITRO_SPDLOG_URL}" STREQUAL "")
    set(_vitro_spdlog_init_url "$ENV{VITRO_SPDLOG_URL}")
endif()
set(VITRO_SPDLOG_URL "${_vitro_spdlog_init_url}" CACHE STRING "spdlog archive URL")
string(REPLACE "\\" "/" _vitro_spdlog_url "${VITRO_SPDLOG_URL}")
set(SPDLOG_WCHAR_FILENAMES ON CACHE BOOL "" FORCE)
set(SPDLOG_DISABLE_DEFAULT_LOGGER ON CACHE BOOL "" FORCE)
set(SPDLOG_INSTALL OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(spdlog
    URL "${_vitro_spdlog_url}"
    URL_HASH SHA256=b11912a82d149792fef33fabd0503b13d54aeac25c1464755461d4108ea71fc2
    SYSTEM
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(spdlog)

add_subdirectory(logging)
add_subdirectory(core)

option(VITRO_BUILD_TESTS "Build native regression checks" OFF)
if(VITRO_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
