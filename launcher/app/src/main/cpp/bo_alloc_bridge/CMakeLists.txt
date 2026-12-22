cmake_minimum_required(VERSION 3.22)
project(bo_alloc_bridge LANGUAGES C)

add_library(bo_alloc_bridge SHARED bo_alloc_bridge.c)

set_target_properties(bo_alloc_bridge PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    LINKER_LANGUAGE C
)

target_compile_options(bo_alloc_bridge PRIVATE
    -Wall
    -Wextra
    -Wpedantic
    -Werror
    -fvisibility=hidden
)

target_link_options(bo_alloc_bridge PRIVATE
    -Wl,-z,max-page-size=16384
    -Wl,-z,global
)

target_link_libraries(bo_alloc_bridge PRIVATE dl)
