cmake_minimum_required(VERSION 3.16)
project(ev3core VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ARM926EJ-S optimization flags (only applied when compiling for ARM)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm" OR CMAKE_C_COMPILER MATCHES "arm")
    add_compile_options(-march=armv5te -mtune=arm926ej-s)
endif()
add_compile_options(-O2 -fPIC -Wall -Wextra)

include_directories(include)

set(SOURCES
    src/device.cpp
    src/motor.cpp
    src/sensor.cpp
    src/ui.cpp
    src/display.cpp
    src/sound.cpp
    src/net.cpp
    src/connection.cpp
    src/c_api.cpp
)

# Shared library for dynamic linking (C++ & C ABI)
add_library(ev3core SHARED ${SOURCES})
target_include_directories(ev3core PUBLIC include)
target_link_libraries(ev3core PRIVATE pthread)

# Static library for direct embedding
add_library(ev3core_static STATIC ${SOURCES})
target_include_directories(ev3core_static PUBLIC include)
target_link_libraries(ev3core_static PRIVATE pthread)
set_target_properties(ev3core_static PROPERTIES OUTPUT_NAME ev3core)

install(TARGETS ev3core ev3core_static DESTINATION lib)
install(DIRECTORY include/ev3 DESTINATION include)
