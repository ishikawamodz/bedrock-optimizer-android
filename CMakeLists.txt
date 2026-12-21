cmake_minimum_required(VERSION 3.22)

project(bedrock_optimizer VERSION 0.4.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(ANDROID)
    set(_bo_default_host_tests OFF)
    set(_bo_default_android_mod ON)
else()
    set(_bo_default_host_tests ON)
    set(_bo_default_android_mod OFF)
endif()

option(BO_BUILD_HOST_TESTS "Build portable core CTest suite and host config_generator" ${_bo_default_host_tests})
option(BO_BUILD_ANDROID_MOD "Build Android arm64-v8a native mod and levi_package target" ${_bo_default_android_mod})
option(LEVI_LINK_PRELOADER "Build and link the preloader target for Android runtime symbol resolution" ON)

set(MOD_ID "bedrock_optimizer" CACHE STRING "LeviLauncher mod package directory name")
set(MOD_NAME "Bedrock Optimizer" CACHE STRING "LeviLauncher mod display name")
set(MOD_AUTHOR "ishikawamodz" CACHE STRING "LeviLauncher mod author")
set(MOD_VERSION "${PROJECT_VERSION}" CACHE STRING "LeviLauncher mod version")
set(MOD_LIBRARY_NAME "bedrock_optimizer" CACHE STRING "Native library name without lib prefix or .so suffix")
set(MOD_MINECRAFT_VERSIONS "[\"1.21.*\", \"1.26.*\"]" CACHE STRING "Raw JSON array for manifest minecraft_versions")
set(MOD_ICON "" CACHE STRING "Optional package-relative icon path")

include(FetchContent)

# Portable header-only JSON library shared by core and Android targets.
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(nlohmann_json)

# Portable C++20 core library (zero Android NDK or preloader-android dependencies).
add_library(bedrock_optimizer_core STATIC
    core/src/Config.cpp
    core/src/SafeMode.cpp
    core/src/MapsProbe.cpp
    core/src/FrameTelemetry.cpp
    core/src/FramePacer.cpp
    core/src/HeadlessPolicy.cpp
    core/src/DoubleTapDetector.cpp
    core/src/Arm64XrefResolver.cpp
)

target_include_directories(bedrock_optimizer_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/core/include"
)

target_link_libraries(bedrock_optimizer_core
    PRIVATE
        nlohmann_json::nlohmann_json
)

target_compile_options(bedrock_optimizer_core
    PRIVATE
        $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-Wall -Wextra -Wpedantic -Werror>
        $<$<BOOL:${ANDROID}>:-fvisibility=hidden -fvisibility-inlines-hidden>
)

if(BO_BUILD_HOST_TESTS)
    if(ANDROID)
        message(FATAL_ERROR "BO_BUILD_HOST_TESTS=ON is only supported on host (non-Android) builds.")
    endif()

    set(LEVI_GENERATED_CONFIG_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated-config")

    add_executable(config_generator
        src/config_generator.cpp
    )

    target_link_libraries(config_generator
        PRIVATE
            bedrock_optimizer_core
    )

    target_compile_options(config_generator
        PRIVATE
            $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-Wall -Wextra -Wpedantic -Werror>
    )

    add_custom_target(levi_generate_config
        COMMAND config_generator "${LEVI_GENERATED_CONFIG_DIR}"
        DEPENDS config_generator
        COMMENT "Generating canonical config.json and config.schema.json"
        VERBATIM
    )

    include(CTest)
    enable_testing()

    function(bo_add_unit_test test_name test_source)
        add_executable(${test_name} ${test_source})
        target_link_libraries(${test_name}
            PRIVATE
                bedrock_optimizer_core
                nlohmann_json::nlohmann_json
        )
        target_compile_options(${test_name}
            PRIVATE
                $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-Wall -Wextra -Wpedantic -Werror>
        )
        add_test(NAME ${test_name} COMMAND ${test_name})
    endfunction()

    bo_add_unit_test(test_config tests/test_config.cpp)
    bo_add_unit_test(test_safe_mode tests/test_safe_mode.cpp)
    bo_add_unit_test(test_maps_probe tests/test_maps_probe.cpp)
    bo_add_unit_test(test_frame_telemetry tests/test_frame_telemetry.cpp)
    bo_add_unit_test(test_frame_pacer tests/test_frame_pacer.cpp)
    bo_add_unit_test(test_headless_policy tests/test_headless_policy.cpp)
    bo_add_unit_test(test_double_tap_detector tests/test_double_tap_detector.cpp)
    bo_add_unit_test(test_arm64_xref_resolver tests/test_arm64_xref_resolver.cpp)
endif()

if(BO_BUILD_ANDROID_MOD)
    if(NOT ANDROID)
        message(FATAL_ERROR "BO_BUILD_ANDROID_MOD=ON requires an Android NDK toolchain build.")
    endif()

    if(NOT CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
        message(FATAL_ERROR
            "Unsupported Android ABI '${CMAKE_ANDROID_ARCH_ABI}'. Bedrock Optimizer targets arm64-v8a only.")
    endif()

    # Pinned to exact LeviLauncher-Android v1.7.8 preloader submodule commit
    # (cc08b40a31471d3e2dedb267f5f17b28da2b0604) because cc08b40a appends ModuleInfo::onKeybind
    # (ABI break against 0.2.3's ModuleInfo struct layout when calling pl::modmenu::registerModule).
    # SOURCE_SUBDIR defers add_subdirectory until explicit Android linking below.
    FetchContent_Declare(
        preloader_android
        URL https://github.com/LiteLDev/preloader-android/archive/cc08b40a31471d3e2dedb267f5f17b28da2b0604.tar.gz
        URL_HASH SHA256=7cde0b815f91e1d428f8164f1bd5ea802dc96a07f1e0705140539eaf4838cb7a
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_SUBDIR cmake/preloader-sdk
    )
    FetchContent_Declare(
        boost_pfr
        GIT_REPOSITORY https://github.com/boostorg/pfr.git
        GIT_TAG boost-1.88.0
        GIT_SHALLOW TRUE
    )
    FetchContent_Declare(
        magic_enum
        GIT_REPOSITORY https://github.com/Neargye/magic_enum.git
        GIT_TAG v0.9.7
        GIT_SHALLOW TRUE
    )
    FetchContent_Declare(
        fmt
        GIT_REPOSITORY https://github.com/fmtlib/fmt.git
        GIT_TAG 11.2.0
        GIT_SHALLOW TRUE
    )

    set(FMT_DOC OFF CACHE BOOL "Disable fmt docs" FORCE)
    set(FMT_TEST OFF CACHE BOOL "Disable fmt tests" FORCE)
    set(FMT_INSTALL OFF CACHE BOOL "Disable fmt install rules" FORCE)

    FetchContent_MakeAvailable(preloader_android boost_pfr magic_enum fmt)

    FetchContent_GetProperties(preloader_android)
    set(LEVI_PRELOADER_INCLUDE_DIR "${preloader_android_SOURCE_DIR}/include")

    if(NOT DEFINED LEVI_PACKAGE_CONFIG_DIR)
        set(LEVI_PACKAGE_CONFIG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/config" CACHE PATH
            "Directory containing config.json and config.schema.json to package")
    endif()

    get_filename_component(LEVI_PACKAGE_CONFIG_DIR "${LEVI_PACKAGE_CONFIG_DIR}" ABSOLUTE)
    set(LEVI_PACKAGE_CONFIG_JSON "${LEVI_PACKAGE_CONFIG_DIR}/config.json")
    set(LEVI_PACKAGE_CONFIG_SCHEMA "${LEVI_PACKAGE_CONFIG_DIR}/config.schema.json")

    if(NOT IS_DIRECTORY "${LEVI_PACKAGE_CONFIG_DIR}")
        message(FATAL_ERROR "LEVI_PACKAGE_CONFIG_DIR must be a directory: ${LEVI_PACKAGE_CONFIG_DIR}")
    endif()
    if(NOT EXISTS "${LEVI_PACKAGE_CONFIG_JSON}")
        message(FATAL_ERROR "LEVI_PACKAGE_CONFIG_DIR must contain config.json: ${LEVI_PACKAGE_CONFIG_JSON}")
    endif()
    if(NOT EXISTS "${LEVI_PACKAGE_CONFIG_SCHEMA}")
        message(FATAL_ERROR "LEVI_PACKAGE_CONFIG_DIR must contain config.schema.json: ${LEVI_PACKAGE_CONFIG_SCHEMA}")
    endif()

    if(LEVI_LINK_PRELOADER AND NOT TARGET preloader)
        add_subdirectory("${preloader_android_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/_preloader_android")
    endif()

    add_library(${MOD_LIBRARY_NAME} SHARED
        src/main.cpp
        src/hooks/GraphicsHooks.cpp
        src/host/HostControls.cpp
        src/engine/EngineProbeRunner.cpp
        src/mod/BedrockOptimizerMod.cpp
    )

    set_target_properties(${MOD_LIBRARY_NAME} PROPERTIES
        OUTPUT_NAME "${MOD_LIBRARY_NAME}"
    )

    # Include ONLY public include/pl/ headers from preloader-android (as SYSTEM to isolate warnings).
    target_include_directories(${MOD_LIBRARY_NAME}
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    target_include_directories(${MOD_LIBRARY_NAME}
        SYSTEM PRIVATE
            "${LEVI_PRELOADER_INCLUDE_DIR}"
    )

    target_compile_options(${MOD_LIBRARY_NAME}
        PRIVATE
            $<$<COMPILE_LANG_AND_ID:CXX,Clang,GNU>:-Wall -Wextra -Wpedantic -Werror -fvisibility=hidden -fvisibility-inlines-hidden>
    )

    target_link_options(${MOD_LIBRARY_NAME}
        PRIVATE
            "-Wl,-z,max-page-size=16384"
    )

    find_library(log-lib log REQUIRED)
    target_link_libraries(${MOD_LIBRARY_NAME}
        PRIVATE
            bedrock_optimizer_core
            ${log-lib}
            nlohmann_json::nlohmann_json
            Boost::pfr
            magic_enum::magic_enum
            fmt::fmt
    )

    if(TARGET preloader)
        target_link_libraries(${MOD_LIBRARY_NAME} PRIVATE preloader)
    else()
        target_link_options(${MOD_LIBRARY_NAME} PRIVATE "-Wl,--unresolved-symbols=ignore-all")
    endif()

    if(NOT CMAKE_STRIP)
        message(FATAL_ERROR "CMAKE_STRIP is required to strip the generated native library.")
    endif()

    add_custom_command(TARGET ${MOD_LIBRARY_NAME} POST_BUILD
        COMMAND "${CMAKE_STRIP}" --strip-unneeded "$<TARGET_FILE:${MOD_LIBRARY_NAME}>"
        COMMENT "Stripping unneeded symbols from $<TARGET_FILE_NAME:${MOD_LIBRARY_NAME}>"
        VERBATIM
    )

    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/manifest.json.in"
        "${CMAKE_CURRENT_BINARY_DIR}/manifest.json"
        @ONLY
    )

    set(LEVI_PACKAGE_ROOT "${CMAKE_CURRENT_BINARY_DIR}/package")
    set(LEVI_PACKAGE_MOD_DIR "${LEVI_PACKAGE_ROOT}/${MOD_ID}")
    set(LEVI_PACKAGE_FILE "${CMAKE_CURRENT_BINARY_DIR}/${MOD_ID}-${MOD_VERSION}-${CMAKE_ANDROID_ARCH_ABI}.levipack")

    set(LEVI_PACKAGE_ICON_COMMAND)
    if(NOT MOD_ICON STREQUAL "")
        if(IS_ABSOLUTE "${MOD_ICON}")
            message(FATAL_ERROR "MOD_ICON must be a package-relative path")
        endif()
        if(MOD_ICON MATCHES "(^|/)\\.\\.(/|$)")
            message(FATAL_ERROR "MOD_ICON must not contain '..'")
        endif()
        set(MOD_ICON_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/${MOD_ICON}")
        if(NOT EXISTS "${MOD_ICON_SOURCE}")
            message(FATAL_ERROR "MOD_ICON does not exist: ${MOD_ICON_SOURCE}")
        endif()
        get_filename_component(MOD_ICON_DIR "${MOD_ICON}" DIRECTORY)
        if(NOT MOD_ICON_DIR STREQUAL "")
            list(APPEND LEVI_PACKAGE_ICON_COMMAND
                COMMAND "${CMAKE_COMMAND}" -E make_directory "${LEVI_PACKAGE_MOD_DIR}/${MOD_ICON_DIR}")
        endif()
        list(APPEND LEVI_PACKAGE_ICON_COMMAND
            COMMAND "${CMAKE_COMMAND}" -E copy "${MOD_ICON_SOURCE}" "${LEVI_PACKAGE_MOD_DIR}/${MOD_ICON}")
    endif()

    add_custom_target(levi_package
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "${LEVI_PACKAGE_ROOT}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${LEVI_PACKAGE_MOD_DIR}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${LEVI_PACKAGE_MOD_DIR}/config"
        COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:${MOD_LIBRARY_NAME}>" "${LEVI_PACKAGE_MOD_DIR}/lib${MOD_LIBRARY_NAME}.so"
        COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_BINARY_DIR}/manifest.json" "${LEVI_PACKAGE_MOD_DIR}/manifest.json"
        ${LEVI_PACKAGE_ICON_COMMAND}
        COMMAND "${CMAKE_COMMAND}" -E copy "${LEVI_PACKAGE_CONFIG_JSON}" "${LEVI_PACKAGE_MOD_DIR}/config/config.json"
        COMMAND "${CMAKE_COMMAND}" -E copy "${LEVI_PACKAGE_CONFIG_SCHEMA}" "${LEVI_PACKAGE_MOD_DIR}/config/config.schema.json"
        COMMAND "${CMAKE_COMMAND}" -E chdir "${LEVI_PACKAGE_ROOT}" "${CMAKE_COMMAND}" -E tar "cf" "${LEVI_PACKAGE_FILE}" --format=zip "${MOD_ID}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
        DEPENDS ${MOD_LIBRARY_NAME}
        COMMENT "Packaging ${MOD_ID} v${MOD_VERSION} (${CMAKE_ANDROID_ARCH_ABI}) for LeviLauncher"
        VERBATIM
    )
endif()
