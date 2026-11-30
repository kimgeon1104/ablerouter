cmake_minimum_required(VERSION 3.22)
project(Ablerouter VERSION 0.5.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if (MSVC)
    add_compile_options(/utf-8)
endif()

add_subdirectory(JUCE)

juce_add_plugin(Ablerouter
    COMPANY_NAME "LocalDev"
    PLUGIN_MANUFACTURER_CODE Lcdv
    PLUGIN_CODE Ablr
    FORMATS VST3
    PRODUCT_NAME "Ablerouter"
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
    Source/TrackBus.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_sources(Ablerouter PRIVATE ${LBM_SOURCES})

target_compile_definitions(Ablerouter PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(Ablerouter
    PRIVATE
        juce::juce_audio_utils
        ole32
        avrt
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Console test: runs the processor against real loopback capture without a DAW.
juce_add_console_app(AblerouterTest PRODUCT_NAME "AblerouterTest")
target_sources(AblerouterTest PRIVATE Tests/TestMain.cpp ${LBM_SOURCES})
target_include_directories(AblerouterTest PRIVATE Source)
target_compile_definitions(AblerouterTest PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_PLUGINHOST_VST3=1)   # --bench-plugin loads other VST3s to compare their cost
target_link_libraries(AblerouterTest PRIVATE
    juce::juce_audio_utils ole32 avrt
    juce::juce_recommended_config_flags)
