cmake_minimum_required(VERSION 3.22)
project(bo_dlopen LANGUAGES C)

add_library(bo_dlopen SHARED bo_dlopen.c)

set_target_properties(bo_dlopen PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    LINKER_LANGUAGE C
)

target_compile_options(bo_dlopen PRIVATE
    -Wall
    -Wextra
    -Wpedantic
    -Werror
    -fvisibility=hidden
)

target_link_options(bo_dlopen PRIVATE
    -Wl,-z,max-page-size=16384
)

target_link_libraries(bo_dlopen PRIVATE dl)
