cmake_minimum_required(VERSION 3.14)
project(vyshbuild-gateway CXX)

find_package(userver COMPONENTS core REQUIRED)

add_executable(${PROJECT_NAME}
    src/main.cpp
    src/handlers.cpp
    src/report_text.cpp
)
target_include_directories(${PROJECT_NAME} PRIVATE src)
target_link_libraries(${PROJECT_NAME} PRIVATE userver::core)
