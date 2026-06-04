cmake_minimum_required(VERSION 3.20)
project(cxx_ruby CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra -Wno-unused-parameter)

add_executable(cxx-ruby
  src/main.cpp
  src/value.cpp
  src/lexer.cpp
  src/parser.cpp
  src/interpreter.cpp
  src/builtins.cpp
  src/builtins_methods.cpp
  src/builtins_dispatch.cpp
)
