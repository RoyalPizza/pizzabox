cmake_minimum_required(VERSION 3.24)

project(pizzabox LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

foreach(CONFIG_TYPE ${CMAKE_CONFIGURATION_TYPES})
    string(TOUPPER "${CONFIG_TYPE}" CONFIG_TYPE_UPPER)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${CONFIG_TYPE_UPPER} "${CMAKE_SOURCE_DIR}/bin")
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${CONFIG_TYPE_UPPER} "${CMAKE_BINARY_DIR}/lib/${CONFIG_TYPE}")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${CONFIG_TYPE_UPPER} "${CMAKE_BINARY_DIR}/lib/${CONFIG_TYPE}")
endforeach()

add_library(tomlc99 STATIC
    third-party/tomlc99/toml.c
)

target_include_directories(tomlc99 PUBLIC
    third-party/tomlc99
)

add_executable(pizzabox
    source/main.cpp
    source/core/game.cpp
    source/core/log.cpp
    source/memory/arena.cpp
    source/resources/resource_manager.cpp
    source/audio/audio_xaudio2.cpp
    source/ui/font.cpp
    source/platform/platform_win32.cpp
    source/renderer/renderer_directx11.cpp
)

add_executable(pack_resources
    tools/pack_resources.cpp
)

add_executable(generate_audio_assets
    tools/generate_audio_assets.cpp
)

set(PIZZABOX_GENERATED_AUDIO
    "${CMAKE_SOURCE_DIR}/resources/audio/music_loop.wav"
    "${CMAKE_SOURCE_DIR}/resources/audio/sfx_a.wav"
    "${CMAKE_SOURCE_DIR}/resources/audio/sfx_b.wav"
)

add_custom_command(
    OUTPUT ${PIZZABOX_GENERATED_AUDIO}
    COMMAND generate_audio_assets ${PIZZABOX_GENERATED_AUDIO}
    DEPENDS generate_audio_assets
    VERBATIM
)

add_custom_target(audio_assets
    DEPENDS ${PIZZABOX_GENERATED_AUDIO}
)

set(PIZZABOX_PACKED_RESOURCES
    resources/textures/block_red.ppm
    resources/textures/block_green.ppm
    resources/textures/block_blue.ppm
    resources/audio/music_loop.wav
    resources/audio/sfx_a.wav
    resources/audio/sfx_b.wav
)

add_custom_command(
    OUTPUT "${CMAKE_SOURCE_DIR}/data.pak"
    COMMAND pack_resources "${CMAKE_SOURCE_DIR}/data.pak" ${PIZZABOX_PACKED_RESOURCES}
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    DEPENDS pack_resources audio_assets ${PIZZABOX_PACKED_RESOURCES}
    VERBATIM
)

add_custom_target(game_resources ALL
    DEPENDS "${CMAKE_SOURCE_DIR}/data.pak"
)

add_dependencies(pizzabox game_resources)

target_include_directories(pizzabox PRIVATE
    source
)

target_compile_definitions(pizzabox PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_link_libraries(pizzabox PRIVATE
    tomlc99
)

if(WIN32)
    target_link_libraries(pizzabox PRIVATE
        user32
        gdi32
        ole32
        d3d11
        dxgi
        d3dcompiler
        xaudio2
    )
endif()

if(MSVC)
    target_compile_options(pizzabox PRIVATE
        /W4
        /WX
        /GR-
    )

    target_compile_options(pack_resources PRIVATE
        /W4
        /WX
        /GR-
    )

    target_compile_options(generate_audio_assets PRIVATE
        /W4
        /WX
        /GR-
    )

    target_compile_options(tomlc99 PRIVATE
        /wd4244
        /wd4267
    )
else()
    target_compile_options(pizzabox PRIVATE
        -Wall
        -Wextra
        -Werror
        -fno-rtti
    )

    target_compile_options(pack_resources PRIVATE
        -Wall
        -Wextra
        -Werror
        -fno-rtti
    )

    target_compile_options(generate_audio_assets PRIVATE
        -Wall
        -Wextra
        -Werror
        -fno-rtti
    )

    target_compile_options(tomlc99 PRIVATE
        -w
    )
endif()
