# A static library fetched by the app (tests/check_cmake_receipt.py). It
# writes its receipt when the consumer has included Pork.cmake.
cmake_minimum_required(VERSION 3.28)
project(clear CXX)

add_library(clear STATIC src/clear.cpp)
target_include_directories(clear PUBLIC include)
target_compile_features(clear PUBLIC cxx_std_23)
add_library(clear::clear ALIAS clear)

if(COMMAND pork_receipt)
  pork_receipt(clear HEADERS include/clear.hpp)
endif()
