cmake_minimum_required(VERSION 3.20)
project(packet_runner LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    enable_testing()
endif()

function(packet_runner_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

add_library(packet_runner_core STATIC
    src/i18n.cpp
    src/network.cpp
    src/engine.cpp
)
target_include_directories(packet_runner_core PUBLIC include)
packet_runner_set_warnings(packet_runner_core)

add_executable(packet_runner src/main.cpp)
target_link_libraries(packet_runner PRIVATE packet_runner_core)
packet_runner_set_warnings(packet_runner)

add_executable(packet_runner_tests
    tests/test_main.cpp
    tests/test_network.cpp
    tests/test_engine.cpp
    tests/test_i18n.cpp
)
target_link_libraries(packet_runner_tests PRIVATE packet_runner_core)
target_include_directories(packet_runner_tests PRIVATE tests)
packet_runner_set_warnings(packet_runner_tests)

add_test(NAME packet_runner_tests COMMAND packet_runner_tests)
