cmake_minimum_required(VERSION 3.22)

set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Build universal binaries")

project(Contour VERSION 0.1.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 9.0.6
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

option(CONTOUR_INSTALL "Copy the built plugins into ~/Library/Audio/Plug-Ins" ON)

juce_add_plugin(Contour
    COMPANY_NAME "Contour Audio"
    BUNDLE_ID com.contouraudio.contour
    PLUGIN_MANUFACTURER_CODE Cntr
    PLUGIN_CODE Cnt1
    PRODUCT_NAME "Contour"
    FORMATS VST3 AU Standalone
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Fx Analyzer
    AU_MAIN_TYPE kAudioUnitType_Effect
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Contour analyses the audio input."
    COPY_PLUGIN_AFTER_BUILD ${CONTOUR_INSTALL})

set(CONTOUR_CORE Source/Analysis.cpp Source/Engine.cpp)

target_sources(Contour PRIVATE
    ${CONTOUR_CORE}
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/TimelineView.cpp)

target_compile_definitions(Contour PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(Contour
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_formats
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Headless check of the analysis: `ContourTest` runs a synthetic melody through
# the engine; `ContourTest file.wav` prints what it finds in a real recording.
juce_add_console_app(ContourTest PRODUCT_NAME "ContourTest")
target_sources(ContourTest PRIVATE ${CONTOUR_CORE} Tests/AnalysisTest.cpp)
target_include_directories(ContourTest PRIVATE Source)
target_compile_definitions(ContourTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(ContourTest
    PRIVATE juce::juce_audio_formats juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags)

# Renders the editor offscreen to a PNG, for checking the drawing without a host.
juce_add_console_app(ContourSnapshot PRODUCT_NAME "ContourSnapshot")
target_sources(ContourSnapshot PRIVATE
    ${CONTOUR_CORE}
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/TimelineView.cpp
    Tests/Snapshot.cpp)
target_include_directories(ContourSnapshot PRIVATE Source)
target_compile_definitions(ContourSnapshot PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(ContourSnapshot
    PRIVATE juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags)
