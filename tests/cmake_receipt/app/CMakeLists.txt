# An app that fetches the library with FetchContent and links it
# (tests/check_cmake_receipt.py). CLEAR_SOURCE_DIR: the library's sources.
cmake_minimum_required(VERSION 3.28)
project(app CXX)

include(Pork)  # CMAKE_MODULE_PATH has pork's cmake/
include(FetchContent)
FetchContent_Declare(clear SOURCE_DIR "${CLEAR_SOURCE_DIR}")
FetchContent_MakeAvailable(clear)

add_executable(app main.cpp)
target_link_libraries(app PRIVATE clear::clear)
pork_analyse(app)
