cmake_minimum_required(VERSION 4.1)
project(MLFQ)

set(CMAKE_CXX_STANDARD 20)
enable_testing()

add_executable(MLFQ main.cpp
        mlfq.hpp
        task.hpp)

if(NOT TARGET Basics)
    add_subdirectory(../Basics Basics_build)
endif()

target_link_libraries(MLFQ PRIVATE Basics)
target_compile_options(MLFQ PRIVATE $<$<CXX_COMPILER_ID:AppleClang>:-fexperimental-library>)

add_subdirectory(tests)
