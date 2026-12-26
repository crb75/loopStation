cmake_minimum_required(VERSION 3.22.1)
project(loopstation CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(oboe REQUIRED CONFIG)

add_library(loopstation SHARED
        LoopEngine.cpp
        TimeStretch.cpp
        Tempo.cpp
        Reverb.cpp Eq.cpp Compressor.cpp
        native-lib.cpp)

target_compile_options(loopstation PRIVATE -Wall -Wextra -O2)
target_link_libraries(loopstation oboe::oboe log)
