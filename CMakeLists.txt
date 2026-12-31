cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME recording_pen)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for ASM and C languages
enable_language(C ASM)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)

# unicode.c includes the code page selected by ffconf.h. Avoid compiling
# CubeMX's standalone code page a second time after regeneration.
if(TARGET FatFs)
    get_target_property(fatfs_sources FatFs SOURCES)
    list(FILTER fatfs_sources EXCLUDE REGEX "/option/cc([0-9]+|sbcs)[.]c$")
    set_property(TARGET FatFs PROPERTY SOURCES "${fatfs_sources}")
    target_sources(FatFs PRIVATE Middlewares/Third_Party/FatFs/src/option/unicode.c)
endif()

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user sources here
    Core/Src/microphone_input.c
    Core/Src/audio_test.c
    Core/Src/audio_output.c
    Core/Src/audio_player.c
    Core/Src/audio_workspace.c
    Core/Src/mp3_decoder.c
    Core/Src/oled.c
    Core/Src/tf_spi.c
    Core/Src/tf_card.c
    Core/Src/oled_font_gb.S
    Core/Src/music_browser.c
    Core/Src/file_browser.c
    Core/Src/buttons.c
)

# 优化解码和 PCM 处理，避免 Debug 下逐帧解码过慢，其余业务代码仍可单步调试。
set_source_files_properties(Core/Src/mp3_decoder.c Core/Src/audio_player.c PROPERTIES COMPILE_OPTIONS "-O2")

# 字模已经生成，修改字库时让 Ninja 同步重新编译对应的汇编文件。
set(oled_font "${CMAKE_CURRENT_SOURCE_DIR}/Assets/font12.bin")
set_source_files_properties(Core/Src/oled_font_gb.S PROPERTIES
    COMPILE_DEFINITIONS "OLED_FONT_FILE=\"${oled_font}\""
    OBJECT_DEPENDS "${oled_font}"
)

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined include paths
    Core/Inc
    Middlewares/Third_Party/minimp3
)

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined symbols
)

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx

    # Add user defined libraries
)

add_custom_command(TARGET ${CMAKE_PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary
            $<TARGET_FILE:${CMAKE_PROJECT_NAME}>
            $<TARGET_FILE_DIR:${CMAKE_PROJECT_NAME}>/${CMAKE_PROJECT_NAME}.bin
    COMMENT "Generating flashable binary"
)
