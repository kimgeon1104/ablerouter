cmake_minimum_required(VERSION 3.22)
project(LoopbackMixer VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if (MSVC)
    add_compile_options(/utf-8)
endif()

add_subdirectory(JUCE)

juce_add_plugin(LoopbackMixer
    COMPANY_NAME "LocalDev"
    PLUGIN_MANUFACTURER_CODE Lcdv
    PLUGIN_CODE Lbmx
    FORMATS VST3
    PRODUCT_NAME "Loopback Mixer"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Fx Tools
    COPY_PLUGIN_AFTER_BUILD FALSE)

set(LBM_SOURCES
    Source/WasapiCommon.cpp
    Source/LoopbackCapture.cpp
    Source/DeviceRender.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_sources(LoopbackMixer PRIVATE ${LBM_SOURCES})

target_compile_definitions(LoopbackMixer PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(LoopbackMixer
    PRIVATE
        juce::juce_audio_utils
        ole32
        avrt
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Console test: runs the processor against real loopback capture without a DAW.
juce_add_console_app(LoopbackMixerTest PRODUCT_NAME "LoopbackMixerTest")
target_sources(LoopbackMixerTest PRIVATE Tests/TestMain.cpp ${LBM_SOURCES})
target_include_directories(LoopbackMixerTest PRIVATE Source)
target_compile_definitions(LoopbackMixerTest PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 LBM_NO_PLUGIN_ENTRY=1)
target_link_libraries(LoopbackMixerTest PRIVATE
    juce::juce_audio_utils ole32 avrt
    juce::juce_recommended_config_flags)
