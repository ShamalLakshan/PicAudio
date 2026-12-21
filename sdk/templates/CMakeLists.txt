cmake_minimum_required(VERSION 3.20)
project(PicAudioSamplePlugin VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(NOT TARGET picaudio_sdk)
    find_package(PicAudioSdk REQUIRED)
endif()

add_library(sample_plugin SHARED
    sample_plugin.c
)

target_compile_definitions(sample_plugin PRIVATE PICAUDIO_PLUGIN_BUILD)
target_link_libraries(sample_plugin PRIVATE picaudio_sdk)

set_target_properties(sample_plugin PROPERTIES
    PREFIX ""
    OUTPUT_NAME "sample_plugin"
)
