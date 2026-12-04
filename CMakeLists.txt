cmake_minimum_required(VERSION 3.20)
project(zeta LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_BUILD_TYPE Release)
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -march=native")

find_package(Threads REQUIRED)

add_executable(zeta
  src/board.cpp
  src/hands.cpp
  src/json.cpp
  src/main.cpp
  src/match.cpp
  src/nnue.cpp
  src/nnue_features.cpp
  src/prover.cpp
  src/search.cpp
  src/text.cpp
  src/zeta.cpp)
target_compile_options(zeta PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(zeta PRIVATE Threads::Threads)
