cmake_minimum_required(VERSION 3.14)
project(vyshbuild-analyze CXX)

find_package(userver COMPONENTS core postgresql REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBZIP REQUIRED IMPORTED_TARGET libzip)

add_executable(${PROJECT_NAME}
    src/main.cpp
    src/handlers.cpp
    src/analyzer.cpp
)
target_include_directories(${PROJECT_NAME} PRIVATE src)
target_link_libraries(${PROJECT_NAME} PRIVATE
    userver::core userver::postgresql PkgConfig::LIBZIP)
    