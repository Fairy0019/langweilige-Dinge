cmake_minimum_required(VERSION 3.20)
project(langweilige_dinge LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The root project only orchestrates three independent tasks. Each task is a
# standalone CMake project in its own directory and can be configured alone.
option(LANGWEILIGE_TASK_01_PREFIX "Include task 01: Prefix" ON)
option(LANGWEILIGE_TASK_02_PACKET_RUNNER "Include task 02 placeholder: Packet Runner" ON)
option(LANGWEILIGE_TASK_03_ROOTED "Include task 03 placeholder: Rooted" ON)

enable_testing()

if(LANGWEILIGE_TASK_01_PREFIX)
    add_subdirectory(modules/01-prefix)
endif()

if(LANGWEILIGE_TASK_02_PACKET_RUNNER)
    add_subdirectory(modules/02-packet-runner)
endif()

if(LANGWEILIGE_TASK_03_ROOTED)
    add_subdirectory(modules/03-rooted)
endif()
