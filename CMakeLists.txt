cmake_minimum_required(VERSION 3.22)

if(APPLE)
    # universal binary (Apple Silicon + Intel), runs on macOS 10.15+
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.15" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Target architectures")
endif()

project(Tamer VERSION 1.5.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# static MSVC runtime: the plug-in does not depend on a VC++ redistributable being installed
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# JUCE: use a local checkout in ./JUCE if present, otherwise fetch JUCE 9.0.6
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt")
    add_subdirectory(JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 9.0.6
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

set(TAMER_FORMATS VST3)
if(APPLE)
    list(APPEND TAMER_FORMATS AU)
endif()

juce_add_plugin(Tamer
    COMPANY_NAME "Osamuyuu"
    PRODUCT_NAME "Tamer"
    PLUGIN_MANUFACTURER_CODE Rply
    PLUGIN_CODE Tmr1
    FORMATS ${TAMER_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Dynamics
    AU_MAIN_TYPE kAudioUnitType_Effect
    BUNDLE_ID com.osamuyuu.tamer
    DESCRIPTION "Dynamic resonance suppressor"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

target_sources(Tamer
    PRIVATE
        Source/DspKernels.cpp
        Source/TamerEngine.cpp
        Source/Params.cpp
        Source/Presets.cpp
        Source/PluginProcessor.cpp
        Source/TamerTheme.cpp
        Source/TamerLookAndFeel.cpp
        Source/SpectrumView.cpp
        Source/PluginEditor.cpp)

target_compile_definitions(Tamer
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

target_compile_options(Tamer PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)

target_link_libraries(Tamer
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------- test tools (not shipped)
option(TAMER_BUILD_TOOLS "Build the test host / UI snapshot tools" ON)
if(TAMER_BUILD_TOOLS)
    juce_add_console_app(TamerHost PRODUCT_NAME "TamerHost")
    target_sources(TamerHost PRIVATE tools/TamerHost.cpp)
    if(WIN32)
        target_sources(TamerHost PRIVATE tools/HostArgs.cpp)   # the command line as Unicode
    endif()
    target_compile_definitions(TamerHost PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
                               JUCE_MODAL_LOOPS_PERMITTED=1)
    if(APPLE)
        target_compile_definitions(TamerHost PRIVATE JUCE_PLUGINHOST_AU=1)
        target_sources(TamerHost PRIVATE tools/TamerHostAU.cpp)   # Audio Unit offline mode and reset (Audio Toolbox)
        # AU hosting uses AUGenericView (CoreAudioKit), not linked automatically for a console app
        target_link_libraries(TamerHost PRIVATE "-framework CoreAudioKit")
    endif()
    target_link_libraries(TamerHost PRIVATE juce::juce_audio_processors juce::juce_audio_formats
                          PUBLIC juce::juce_recommended_config_flags)

    juce_add_console_app(TamerUiShot PRODUCT_NAME "TamerUiShot")
    target_sources(TamerUiShot PRIVATE
        tools/TamerUiShot.cpp
        Source/DspKernels.cpp
        Source/TamerEngine.cpp
        Source/Params.cpp
        Source/Presets.cpp
        Source/PluginProcessor.cpp
        Source/TamerTheme.cpp
        Source/TamerLookAndFeel.cpp
        Source/SpectrumView.cpp
        Source/PluginEditor.cpp)
    if(WIN32)
        target_sources(TamerUiShot PRIVATE tools/HostArgs.cpp)
    endif()
    target_compile_definitions(TamerUiShot PRIVATE "JucePlugin_Name=\"Tamer\"" "JucePlugin_VersionString=\"${PROJECT_VERSION}\""
                               JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
                               JUCE_MODAL_LOOPS_PERMITTED=1)
    target_compile_options(TamerUiShot PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    target_link_libraries(TamerUiShot PRIVATE juce::juce_audio_utils juce::juce_dsp
                          PUBLIC juce::juce_recommended_config_flags)
endif()
