cmake_minimum_required(VERSION 3.22)
project(StutterBack VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# JUCE is downloaded automatically the first time you configure (needs internet + git).
include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.4
    GIT_SHALLOW    ON)
FetchContent_MakeAvailable(JUCE)

option(COPY_AFTER_BUILD "Copy the VST3 into your system plugin folder after building" ON)

juce_add_plugin(StutterBack
    COMPANY_NAME               "StutterBack"
    PLUGIN_MANUFACTURER_CODE   Stbk
    PLUGIN_CODE                Stb1
    FORMATS                    VST3 Standalone
    PRODUCT_NAME               "StutterBack"
    IS_SYNTH                   FALSE
    NEEDS_MIDI_INPUT           FALSE
    NEEDS_MIDI_OUTPUT          FALSE
    COPY_PLUGIN_AFTER_BUILD    ${COPY_AFTER_BUILD})

target_sources(StutterBack PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_compile_definitions(StutterBack PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(StutterBack
    PRIVATE
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)
