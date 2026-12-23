cmake_minimum_required(VERSION 3.20)
project(task_03_rooted LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Placeholder: task 03 has no code yet. It stays a standalone configureable
# project so it can be built independently without touching other tasks.
message(STATUS "Task 03 (Rooted) is planned: no executable targets yet.")

add_custom_target(task_03_status ALL
    COMMAND ${CMAKE_COMMAND} -E echo "Task 03 (Rooted) is planned: see modules/03-rooted/ROADMAP.md"
    VERBATIM
)
