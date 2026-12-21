cmake_minimum_required(VERSION 3.22)

project(XYPad VERSION 1.3.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static runtime so the plugin doesn't need extra Visual C++ DLLs
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)
if(DEFINED JUCE_LOCAL_PATH)
    add_subdirectory(${JUCE_LOCAL_PATH} juce)
else()
    FetchContent_Declare(
        JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.4
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

juce_add_plugin(XYPad
    COMPANY_NAME            "Ireground"
    PLUGIN_MANUFACTURER_CODE Irgd
    PLUGIN_CODE             XyPd
    FORMATS                 VST3
    PRODUCT_NAME            "XYPad"
    IS_SYNTH                FALSE
    NEEDS_MIDI_INPUT        TRUE
    NEEDS_MIDI_OUTPUT       TRUE
    IS_MIDI_EFFECT          FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES         Fx Tools)

juce_generate_juce_header(XYPad)

set(XYP_SOURCES
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/ThemePanel.cpp
    Source/ReaperBridge.cpp)
target_sources(XYPad PRIVATE ${XYP_SOURCES})

target_compile_definitions(XYPad PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(XYPad
    PRIVATE
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# Local checks only (the Windows build doesn't need them): cmake -DXYP_TESTS=ON
if(XYP_TESTS)
    add_executable(xyp_test tests/plugin_test.cpp)
    target_link_libraries(xyp_test PRIVATE XYPad juce::juce_audio_utils)
    target_include_directories(xyp_test PRIVATE Source $<TARGET_PROPERTY:XYPad,INCLUDE_DIRECTORIES>)
    target_compile_definitions(xyp_test PRIVATE $<TARGET_PROPERTY:XYPad,COMPILE_DEFINITIONS>)
endif()
