cmake_minimum_required(VERSION 3.25)
project(NesVrc6Vsti LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Wszystko statycznie: host foobara nie znajdzie bibliotek MinGW.
add_compile_options(-Wall -Wextra -O2)
add_link_options(-static -static-libgcc -static-libstdc++)

if(EXISTS ${CMAKE_SOURCE_DIR}/src/vst/Plugin.cpp)
    add_library(NesVrc6 SHARED src/vst/Plugin.cpp src/vst/NesVrc6.def)
    set_target_properties(NesVrc6 PROPERTIES PREFIX "")
endif()

add_executable(render tools/render.cpp)
add_executable(trace tools/trace.cpp)
target_link_options(trace PRIVATE -municode)
add_executable(faults tools/faults.cpp)
target_link_options(faults PRIVATE -municode)
target_link_options(render PRIVATE -municode)
if(EXISTS ${CMAKE_SOURCE_DIR}/tools/evaluate.cpp)
    add_executable(evaluate tools/evaluate.cpp)
    target_link_options(evaluate PRIVATE -municode)
endif()

enable_testing()
add_executable(robustness_test EXCLUDE_FROM_ALL tests/robustness_test.cpp)
target_compile_definitions(robustness_test PRIVATE _GLIBCXX_ASSERTIONS)
target_compile_options(robustness_test PRIVATE -ftrapv)
add_test(NAME robustness COMMAND robustness_test)

# Test zgodnosci ukladu z emulatorem, z ktorego pochodzi
set(NITRONES_DIR "${CMAKE_SOURCE_DIR}/../NitroNES" CACHE PATH "Repozytorium NitroNES")
if(EXISTS ${NITRONES_DIR}/src/core/APU.h)
    add_executable(chip_test EXCLUDE_FROM_ALL tests/chip_test.cpp)
    target_include_directories(chip_test SYSTEM PRIVATE ${NITRONES_DIR}/src)
    add_test(NAME chip COMMAND chip_test)
endif()
