cmake_minimum_required(VERSION 3.20)
project(prefix LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    enable_testing()
endif()

add_library(prefix_core STATIC
    src/ip.cpp
    src/topology.cpp
    src/traffic.cpp
    src/stats.cpp
    src/scenario.cpp
    src/simulator.cpp
    src/level.cpp
    src/vlsm.cpp
    src/operations.cpp
    src/routing_protocols.cpp
)

target_include_directories(prefix_core PUBLIC include)

function(prefix_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

prefix_set_warnings(prefix_core)

add_executable(prefix_sim src/main.cpp)
target_link_libraries(prefix_sim PRIVATE prefix_core)
prefix_set_warnings(prefix_sim)

add_executable(prefix_plan src/plan_main.cpp)
target_link_libraries(prefix_plan PRIVATE prefix_core)
prefix_set_warnings(prefix_plan)

add_executable(prefix_lab src/lab_main.cpp)
target_link_libraries(prefix_lab PRIVATE prefix_core)
prefix_set_warnings(prefix_lab)

add_executable(prefix_tests
    tests/test_main.cpp
    tests/test_ip.cpp
    tests/test_trie.cpp
    tests/test_containers.cpp
    tests/test_scenario.cpp
    tests/test_simulator.cpp
    tests/test_level.cpp
    tests/test_vlsm.cpp
    tests/test_probability.cpp
    tests/test_operations.cpp
    tests/test_acl.cpp
    tests/test_routing_protocols.cpp
    tests/test_domain_tree.cpp
    tests/test_lru_cache.cpp
)
target_link_libraries(prefix_tests PRIVATE prefix_core)
target_include_directories(prefix_tests PRIVATE tests)
prefix_set_warnings(prefix_tests)

add_test(NAME prefix_tests COMMAND prefix_tests)
