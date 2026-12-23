add_library(prefix_core STATIC
    src/ip.cpp
    src/topology.cpp
    src/traffic.cpp
    src/stats.cpp
    src/scenario.cpp
    src/simulator.cpp
)

target_include_directories(prefix_core PUBLIC include)

if(MSVC)
    target_compile_options(prefix_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(prefix_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(prefix_sim src/main.cpp)
target_link_libraries(prefix_sim PRIVATE prefix_core)
if(MSVC)
    target_compile_options(prefix_sim PRIVATE /W4 /permissive-)
else()
    target_compile_options(prefix_sim PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(prefix_tests
    tests/test_main.cpp
    tests/test_ip.cpp
    tests/test_trie.cpp
    tests/test_containers.cpp
    tests/test_scenario.cpp
    tests/test_simulator.cpp
)
target_link_libraries(prefix_tests PRIVATE prefix_core)
target_include_directories(prefix_tests PRIVATE tests)
if(MSVC)
    target_compile_options(prefix_tests PRIVATE /W4 /permissive-)
else()
    target_compile_options(prefix_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME prefix_tests COMMAND prefix_tests)
