cmake_minimum_required(VERSION 3.16)

project(docsearch LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Shared search-engine implementation.
add_library(docsearch_lib
    src/IndexStore.cpp
    src/InvertedIndex.cpp
    src/SearchEngine.cpp
    src/TermHashTable.cpp
    src/Tokenizer.cpp
)

# Public headers are stored under include/docsearch.
target_include_directories(docsearch_lib PUBLIC include)

# Interactive command-line application.
add_executable(docsearch src/main.cpp)
target_link_libraries(docsearch PRIVATE docsearch_lib)

# Persistence test.
enable_testing()
add_executable(test_persistence src/test_persistence.cpp)
target_link_libraries(test_persistence PRIVATE docsearch_lib)
add_test(NAME persistence COMMAND test_persistence)

# Snapshot validation and overflow tests.
add_executable(test_snapshot_validation tests/test_snapshot_validation.cpp)
target_link_libraries(test_snapshot_validation PRIVATE docsearch_lib)
add_test(NAME snapshot_validation COMMAND test_snapshot_validation)