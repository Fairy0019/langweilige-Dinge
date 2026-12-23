add_library(prefix_core STATIC
    src/ip.cpp
    src/topology.cpp
    src/traffic.cpp
    src/stats.cpp
    src/scenario.cpp
    src/simulator.cpp
    src/level.cpp
    src/vlsm.cpp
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

add_executable(prefix_tests
    tests/test_main.cpp
    tests/test_ip.cpp
    tests/test_trie.cpp
    tests/test_containers.cpp
    tests/test_scenario.cpp
    tests/test_simulator.cpp
    tests/test_level.cpp
    tests/test_vlsm.cpp
)
target_link_libraries(prefix_tests PRIVATE prefix_core)
target_include_directories(prefix_tests PRIVATE tests)
prefix_set_warnings(prefix_tests)

add_test(NAME prefix_tests COMMAND prefix_tests)
