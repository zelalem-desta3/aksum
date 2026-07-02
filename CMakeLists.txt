cmake_minimum_required(VERSION 3.10)
project(aksum VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

file(GLOB_RECURSE SOURCES "src/*.c")
include_directories(include src)

add_executable(aksumc ${SOURCES})
target_include_directories(aksumc PRIVATE include)
target_compile_options(aksumc PRIVATE -Wall -Wextra -O2)
target_link_libraries(aksumc m)

install(TARGETS aksumc DESTINATION bin)
install(FILES include/aksum.h DESTINATION include)
