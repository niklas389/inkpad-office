cmake_minimum_required(VERSION 3.16)
project(inkcore CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra)

add_library(inkcore STATIC
  src/model.cpp src/json.cpp src/storage.cpp src/editor.cpp src/render.cpp src/export.cpp)
target_include_directories(inkcore PUBLIC include)

add_executable(inkcore-export tools/inkcore_export.cpp)
target_link_libraries(inkcore-export inkcore)

option(INKCORE_TESTS "Build tests" ON)
if(INKCORE_TESTS)
  enable_testing()
  add_executable(inkcore-tests tests/tests.cpp)
  target_link_libraries(inkcore-tests inkcore)
  add_test(NAME inkcore-tests COMMAND inkcore-tests)
endif()
