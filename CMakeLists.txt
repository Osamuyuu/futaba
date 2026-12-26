cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Target architectures")
endif()

project(Futaba VERSION 1.1.1)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# static MSVC runtime: the plug-in does not depend on a VC++ redistributable being installed
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# JUCE: an existing checkout given with -DFUTABA_JUCE_DIR=..., else ./JUCE, else fetch JUCE 9.0.6
set(FUTABA_JUCE_DIR "" CACHE PATH "Existing JUCE checkout to build against (optional)")
if(FUTABA_JUCE_DIR AND EXISTS "${FUTABA_JUCE_DIR}/CMakeLists.txt")
    add_subdirectory("${FUTABA_JUCE_DIR}" "${CMAKE_BINARY_DIR}/JUCE")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt")
    add_subdirectory(JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 9.0.6
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

set(FUTABA_FORMATS VST3)
if(APPLE)
    list(APPEND FUTABA_FORMATS AU)
endif()

juce_add_plugin(Futaba
    COMPANY_NAME "Osamuyuu"
    PRODUCT_NAME "Futaba"
    PLUGIN_MANUFACTURER_CODE Rply
    PLUGIN_CODE Ftb1
    FORMATS ${FUTABA_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx EQ
    AU_MAIN_TYPE kAudioUnitType_Effect
    BUNDLE_ID com.osamuyuu.futaba
    DESCRIPTION "EQ that treats the transient and tonal parts of a sound separately"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

set(FUTABA_SOURCES
    Source/Params.cpp
    Source/EqBand.cpp
    Source/SplitEngine.cpp
    Source/Masking.cpp
    Source/Engine.cpp
    Source/Presets.cpp
    Source/PluginProcessor.cpp
    Source/Theme.cpp
    Source/LookAndFeel.cpp
    Source/Widgets.cpp
    Source/EqPlot.cpp
    Source/BandEditor.cpp
    Source/HiddenSettings.cpp
    Source/SimpleStrip.cpp
    Source/MasterPanel.cpp
    Source/PluginEditor.cpp)

target_sources(Futaba PRIVATE ${FUTABA_SOURCES})

target_compile_definitions(Futaba
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

target_compile_options(Futaba PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)

target_link_libraries(Futaba
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------- test tools (not shipped)
option(FUTABA_BUILD_TOOLS "Build the test host / UI snapshot tools" ON)
if(FUTABA_BUILD_TOOLS)
    juce_add_console_app(TestHost PRODUCT_NAME "TestHost")
    target_sources(TestHost PRIVATE tools/Host.cpp)
    if(WIN32)
        target_sources(TestHost PRIVATE tools/HostArgs.cpp)
    endif()
    target_compile_definitions(TestHost PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
                               JUCE_MODAL_LOOPS_PERMITTED=1)
    if(APPLE)
        target_compile_definitions(TestHost PRIVATE JUCE_PLUGINHOST_AU=1)
        target_link_libraries(TestHost PRIVATE "-framework CoreAudioKit")
    endif()
    target_compile_options(TestHost PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    target_link_libraries(TestHost PRIVATE juce::juce_audio_processors juce::juce_audio_formats
                          PUBLIC juce::juce_recommended_config_flags)

    juce_add_console_app(UiShot PRODUCT_NAME "UiShot")
    target_sources(UiShot PRIVATE tools/UiShot.cpp ${FUTABA_SOURCES})
    if(WIN32)
        target_sources(UiShot PRIVATE tools/HostArgs.cpp)
    endif()
    target_compile_definitions(UiShot PRIVATE "JucePlugin_Name=\"Futaba\"" "JucePlugin_VersionString=\"${PROJECT_VERSION}\""
                               JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_compile_options(UiShot PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    target_link_libraries(UiShot PRIVATE juce::juce_audio_utils juce::juce_dsp
                          PUBLIC juce::juce_recommended_config_flags)
endif()
