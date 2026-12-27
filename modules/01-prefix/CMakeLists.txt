cmake_minimum_required(VERSION 3.20)
project(prefix LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    enable_testing()
endif()

option(PREFIX_ENABLE_TLS "Enable TLS via Windows SChannel (Windows only)" ON)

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
    src/ipv6.cpp
    src/vlan_stp.cpp
    src/net_protocol.cpp
    src/tcp_socket.cpp
    src/tls_socket.cpp
    src/crypto.cpp
    src/auth.cpp
    src/i18n.cpp
    src/arena_server.cpp
)

target_include_directories(prefix_core PUBLIC include)
if(WIN32)
    target_link_libraries(prefix_core PUBLIC ws2_32 secur32 crypt32)
    if(PREFIX_ENABLE_TLS)
        target_compile_definitions(prefix_core PUBLIC PREFIX_HAS_TLS=1)
    endif()
endif()

function(prefix_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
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

add_executable(prefix_server src/server_main.cpp)
target_link_libraries(prefix_server PRIVATE prefix_core)
prefix_set_warnings(prefix_server)

add_executable(prefix_client src/client_main.cpp)
target_link_libraries(prefix_client PRIVATE prefix_core)
prefix_set_warnings(prefix_client)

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
    tests/test_nat.cpp
    tests/test_ipv6.cpp
    tests/test_vlan_stp.cpp
    tests/test_net_protocol.cpp
    tests/test_arena_server.cpp
    tests/test_tls.cpp
    tests/test_crypto_auth.cpp
    tests/test_arena_polish.cpp
    tests/test_i18n.cpp
)
target_link_libraries(prefix_tests PRIVATE prefix_core)
target_include_directories(prefix_tests PRIVATE tests)
target_compile_definitions(prefix_tests PRIVATE PREFIX_TEST_CERT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/certs")
prefix_set_warnings(prefix_tests)

add_test(NAME prefix_tests COMMAND prefix_tests)
