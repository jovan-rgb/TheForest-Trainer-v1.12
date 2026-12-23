cmake_minimum_required(VERSION 3.20)
project(TheForestTrainerV112 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# ---------------------------------------------------------------- trainer (Windows GUI)
add_executable(TheForestTrainer WIN32 src/main.cpp)
set_target_properties(TheForestTrainer PROPERTIES
    OUTPUT_NAME "TheForestTrainer-v1.12"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

if(MSVC)
    target_compile_definitions(TheForestTrainer PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(TheForestTrainer PRIVATE /W3 /EHsc /utf-8)
    target_link_libraries(TheForestTrainer PRIVATE kernel32 user32 gdi32 comctl32 psapi advapi32)
else()
    target_compile_options(TheForestTrainer PRIVATE -Wall -Wextra -Wno-unused-parameter)
    target_link_libraries(TheForestTrainer PRIVATE kernel32 user32 gdi32 comctl32 psapi advapi32)
endif()

# ---------------------------------------------------------------- core unit tests
enable_testing()
add_executable(test_core tests/test_core.cpp)
set_target_properties(test_core PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
if(MSVC)
    target_compile_options(test_core PRIVATE /W3 /EHsc /utf-8)
else()
    target_compile_options(test_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
add_test(NAME test_core COMMAND test_core)
