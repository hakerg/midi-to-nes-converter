cmake_minimum_required(VERSION 3.25)
project(NesVrc6Vsti LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Wszystko statycznie: host foobara nie znajdzie bibliotek MinGW.
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wall$<SEMICOLON>-Wextra$<SEMICOLON>-O2>)
add_link_options(-static -static-libgcc -static-libstdc++)

# Wtyczka VST2
add_library(NesVrc6 SHARED src/vst/Plugin.cpp src/vst/NesVrc6.def)
set_target_properties(NesVrc6 PROPERTIES PREFIX "")
target_link_libraries(NesVrc6 PRIVATE gdi32 user32)

# Eksport do plikow: okno albo wiersz polecen
add_executable(NesVrc6Export src/app/main.cpp src/app/app.rc)
target_link_options(NesVrc6Export PRIVATE -municode)
target_link_libraries(NesVrc6Export PRIVATE gdi32 user32 ole32 uuid shell32 dwmapi)

enable_testing()
add_executable(robustness_test EXCLUDE_FROM_ALL tests/robustness_test.cpp)
target_compile_definitions(robustness_test PRIVATE _GLIBCXX_ASSERTIONS)
target_compile_options(robustness_test PRIVATE -ftrapv)
add_test(NAME robustness COMMAND robustness_test)
add_executable(plugin_test EXCLUDE_FROM_ALL tests/plugin_test.cpp)
target_link_options(plugin_test PRIVATE -municode)
target_link_libraries(plugin_test PRIVATE gdi32 user32)
add_test(NAME plugin COMMAND plugin_test $<TARGET_FILE:NesVrc6>)
add_executable(export_test EXCLUDE_FROM_ALL tests/export_test.cpp)
target_link_options(export_test PRIVATE -municode)
add_test(NAME export COMMAND export_test $<TARGET_FILE:NesVrc6Export>)

# Testy z emulatorem NitroNES: zgodnosc ukladu oraz wyeksportowanych plikow NSF i .nes
set(NITRONES_DIR "${CMAKE_SOURCE_DIR}/../NitroNES" CACHE PATH "Repozytorium NitroNES")
if(EXISTS ${NITRONES_DIR}/src/core/APU.h)
    add_executable(chip_test EXCLUDE_FROM_ALL tests/chip_test.cpp)
    target_include_directories(chip_test SYSTEM PRIVATE ${NITRONES_DIR}/src)
    add_test(NAME chip COMMAND chip_test)
    add_executable(cartridge_test EXCLUDE_FROM_ALL tests/cartridge_test.cpp ${NITRONES_DIR}/src/core/NESSystem.cpp)
    target_include_directories(cartridge_test SYSTEM PRIVATE ${NITRONES_DIR} ${NITRONES_DIR}/src)
    target_link_options(cartridge_test PRIVATE -municode)
    set_source_files_properties(${NITRONES_DIR}/src/core/NESSystem.cpp PROPERTIES COMPILE_OPTIONS -w)
    add_test(NAME cartridge COMMAND cartridge_test)
    add_test(NAME cartridge_loops COMMAND cartridge_test --loops)
endif()
