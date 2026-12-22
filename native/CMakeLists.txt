cmake_minimum_required(VERSION 3.21)

# Native half of the splitscreen mod: a 32-bit .asi that CrabeLoader loads from mods\splitscreen\.
project(SplitscreenNative VERSION 1.0.0 LANGUAGES CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "Build for Win32: cmake -A Win32")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_library(splitscreen SHARED src/plugin.cpp)
set_target_properties(splitscreen PROPERTIES SUFFIX ".asi" PREFIX "")
target_include_directories(splitscreen PRIVATE include src)
target_compile_definitions(splitscreen PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

if(MSVC)
    target_compile_options(splitscreen PRIVATE /W4 /utf-8 /permissive-)
endif()
