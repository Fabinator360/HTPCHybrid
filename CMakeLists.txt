cmake_minimum_required(VERSION 3.10.0)
project(HTPCHybrid VERSION 0.1.0 LANGUAGES C CXX)

add_executable(HTPCHybrid
    WIN32
    src/main.cpp
    src/HtpcController.cpp
    include/HtpcController.hpp
    include/ProcessManager.hpp
    src/ProcessManager.cpp
    include/Logger.hpp
    src/Logger.cpp
)

add_executable(
    HtpcTrigger
    WIN32
    src/HtpcTrigger.cpp
)

target_include_directories(HTPCHybrid PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(HTPCHybrid PRIVATE cxx_std_17)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)