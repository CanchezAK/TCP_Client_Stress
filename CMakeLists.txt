cmake_minimum_required(VERSION 3.5)
project(tcp_client C)

# Решение: C99 с POSIX-совместимостью
set(CMAKE_C_COMPILER gcc)
set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(MSVC)
    add_compile_options(/W4)
else()
    add_compile_options(-Wall -Wextra -pedantic
        -D_POSIX_C_SOURCE=200112L
    )
endif()

add_executable(tcp_client main.c)

# Windows
if(WIN32)
    target_link_libraries(tcp_client PRIVATE ws2_32)
endif()