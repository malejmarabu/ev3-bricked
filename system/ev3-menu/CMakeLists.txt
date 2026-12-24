cmake_minimum_required(VERSION 3.16)
project(ev3menu VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Optimization flags
if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm" OR CMAKE_C_COMPILER MATCHES "arm")
    add_compile_options(
        -O3
        -march=armv5te
        -mtune=arm926ej-s
        -fPIC
        -Wall
        -Wextra
    )
else()
    add_compile_options(
        -O3
        -fPIC
        -Wall
        -Wextra
    )
endif()

include_directories(
    include
    include/screens
    ../libev3core/include
    ../ev3link # launch.hpp
)

file(GLOB_RECURSE MENU_SOURCES
    src/*.cpp
    src/screens/*.cpp
)

add_executable(ev3menu ${MENU_SOURCES})

# The menu is the first program on the brick. With the libraries inside it loads faster:
# less is read from the SD card and almost no symbols are looked up.
target_compile_options(ev3menu PRIVATE -ffunction-sections -fdata-sections)
target_link_options(ev3menu PRIVATE -static-libstdc++ -static-libgcc -Wl,--gc-sections -s)
target_link_libraries(ev3menu PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../libev3core/build/libev3core.a
    pthread
)
