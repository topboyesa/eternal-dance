# Eternal Dance - build with:
#     cmake -B build
#     cmake --build build --config Release
# The libraries below are downloaded and built automatically the first time:
#   raylib 6.2        graphics, window and input
#   IXWebSocket 13.0  the connection to the chat server
#   nlohmann/json     reading and writing chat messages

cmake_minimum_required(VERSION 3.22)
project(eternal_dance LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()

include(FetchContent)
FetchContent_Declare(raylib URL https://github.com/raysan5/raylib/archive/refs/tags/6.2.tar.gz)
FetchContent_Declare(ixwebsocket URL https://github.com/machinezone/IXWebSocket/archive/refs/tags/v13.0.0.tar.gz)
FetchContent_Declare(json URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(USE_TLS OFF CACHE BOOL "" FORCE)    # plain ws:// only, so no OpenSSL is needed
set(USE_ZLIB OFF CACHE BOOL "" FORCE)   # no compression, so no zlib is needed
set(IXWEBSOCKET_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(raylib ixwebsocket json)

add_executable(lifegame lifegame.cpp life.hpp chat.cpp chat.hpp)
target_compile_definitions(lifegame PRIVATE ETERNAL_DANCE_CHAT)
target_link_libraries(lifegame PRIVATE raylib ixwebsocket::ixwebsocket nlohmann_json::nlohmann_json)
if(MSVC)
  target_compile_options(lifegame PRIVATE /W3)
else()
  target_compile_options(lifegame PRIVATE -Wall -Wextra)
endif()
if(MINGW)
  # bake in the MinGW runtime so lifegame.exe also starts with a double-click
  target_link_options(lifegame PRIVATE -static)
endif()
