cmake_minimum_required(VERSION 3.13)
project(fryfish CXX)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# The engine, to use from C++: cpp/player.h
file(GLOB FRYFISH_FILES CONFIGURE_DEPENDS cpp/*.cpp)
add_library(fryfish STATIC ${FRYFISH_FILES})
target_compile_features(fryfish PUBLIC cxx_std_20)
target_include_directories(fryfish PUBLIC cpp)

# The engine as a program, for any chess interface that speaks UCI.
find_package(Threads REQUIRED)
add_executable(fryfish-uci tools/uci.cpp)
target_link_libraries(fryfish-uci PRIVATE fryfish Threads::Threads)
