cmake_minimum_required(VERSION 3.13)
project(Fryfish)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

file(GLOB ENGINE_FILES CONFIGURE_DEPENDS ../cpp/*.cpp ../cpp/core/*.cpp)
add_library(Fryfish SHARED ${ENGINE_FILES} src/main/cpp/cpp-adapter.cpp)
target_include_directories(Fryfish PRIVATE ../cpp)

# All arithmetic: without the optimiser a move at 3100 takes a minute, so it
# stays on in a debug build too.
set_source_files_properties(${ENGINE_FILES} PROPERTIES COMPILE_OPTIONS "-O3")

include(${CMAKE_SOURCE_DIR}/../nitrogen/generated/android/Fryfish+autolinking.cmake)

find_library(LOG_LIB log)
target_link_libraries(Fryfish ${LOG_LIB} android)
# Phones with 16 KB memory pages refuse a library aligned to less.
target_link_options(Fryfish PRIVATE "-Wl,-z,max-page-size=16384")
