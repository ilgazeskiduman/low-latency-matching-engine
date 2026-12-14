cmake_minimum_required(VERSION 3.16)
project(matching_engine LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(order_book src/order_book.cpp)
target_include_directories(order_book PUBLIC include)
if(MSVC)
    target_compile_options(order_book PRIVATE /W4)
else()
    target_compile_options(order_book PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_executable(matching_engine src/main.cpp)
target_link_libraries(matching_engine PRIVATE order_book)
add_executable(order_book_tests tests/order_book_tests.cpp)
target_link_libraries(order_book_tests PRIVATE order_book)
add_executable(order_book_benchmark benchmarks/order_book_benchmark.cpp)
target_link_libraries(order_book_benchmark PRIVATE order_book)
target_compile_definitions(order_book_benchmark PRIVATE MATCHING_REUSE_RESULT)
add_executable(order_book_benchmark_compat benchmarks/order_book_benchmark.cpp)
target_link_libraries(order_book_benchmark_compat PRIVATE order_book)
add_executable(order_book_benchmark_v1 baseline/src/order_book.cpp benchmarks/order_book_benchmark.cpp)
target_include_directories(order_book_benchmark_v1 PRIVATE baseline/include)
enable_testing()
add_test(NAME order_book_tests COMMAND order_book_tests)

# Same deterministic event tape, separate engine implementations.
add_executable(replay_v1 baseline/src/order_book.cpp replay-lab/market_replay.cpp)
target_include_directories(replay_v1 PRIVATE baseline/include)
add_executable(replay_v2 replay-lab/market_replay.cpp)
target_link_libraries(replay_v2 PRIVATE order_book)
target_compile_definitions(replay_v2 PRIVATE MATCHING_REUSE_RESULT)
add_test(NAME replay_equivalence
    COMMAND ${CMAKE_COMMAND}
        "-DREPLAY_V1=$<TARGET_FILE:replay_v1>"
        "-DREPLAY_V2=$<TARGET_FILE:replay_v2>"
        "-DEDGE_TAPE=${CMAKE_CURRENT_SOURCE_DIR}/replay-lab/edge_events.csv"
        "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/replay-check"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/replay_equivalence.cmake")
