cmake_minimum_required(VERSION 3.14)
project(vyshbuild-analyzer-tests CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(COVERAGE "Сборка с инструментированием для отчёта о покрытии" OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBZIP REQUIRED IMPORTED_TARGET libzip)

include(FetchContent)
FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

enable_testing()

add_executable(analyzer_tests
    test_analyzer.cpp
    ../src/analyzer.cpp
)
target_include_directories(analyzer_tests PRIVATE ../src)
target_link_libraries(analyzer_tests PRIVATE GTest::gtest_main PkgConfig::LIBZIP)

if(COVERAGE)
    target_compile_options(analyzer_tests PRIVATE --coverage -O0 -g)
    target_link_options(analyzer_tests PRIVATE --coverage)
endif()

include(GoogleTest)
gtest_discover_tests(analyzer_tests)
