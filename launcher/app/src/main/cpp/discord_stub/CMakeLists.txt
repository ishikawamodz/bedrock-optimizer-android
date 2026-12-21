cmake_minimum_required(VERSION 3.22)

add_library(discord_partner_sdk SHARED
    discord_partner_sdk_stub.c
)

set_target_properties(discord_partner_sdk PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    OUTPUT_NAME "discord_partner_sdk"
)

target_compile_options(discord_partner_sdk PRIVATE
    -Wall
    -Wextra
    -Werror
    -fvisibility=hidden
)

if(ANDROID)
    target_link_options(discord_partner_sdk PRIVATE
        "-Wl,-z,max-page-size=16384"
        "-Wl,-soname,libdiscord_partner_sdk.so"
    )
endif()
