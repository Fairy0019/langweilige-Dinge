cmake_minimum_required(VERSION 3.20)
project(task_02_packet_runner LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Placeholder: task 02 has no code yet. It stays a standalone configureable
# project so it can be built independently without touching other tasks.
message(STATUS "Task 02 (Packet Runner) is planned: no executable targets yet.")

add_custom_target(task_02_status ALL
    COMMAND ${CMAKE_COMMAND} -E echo "Task 02 (Packet Runner) is planned: see modules/02-packet-runner/ROADMAP.md"
    VERBATIM
)
