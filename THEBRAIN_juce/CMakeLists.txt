cmake_minimum_required(VERSION 3.22)
project(THEBRAIN VERSION 0.1.0)
set(CMAKE_CXX_STANDARD 17)

include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(THEBRAIN
    COMPANY_NAME "mojavemasri" PLUGIN_MANUFACTURER_CODE Mjvm PLUGIN_CODE Brn1
    FORMATS VST3 AU Standalone PRODUCT_NAME "THEBRAIN"
    NEEDS_MIDI_INPUT TRUE MICROPHONE_PERMISSION_ENABLED TRUE)
target_sources(THEBRAIN PRIVATE Source/Plugin.cpp)
file(GLOB BRAIN_FILES CONFIGURE_DEPENDS Assets/*.jpg Config/*.yaml)
juce_add_binary_data(BrainAssets SOURCES ${BRAIN_FILES})
set_target_properties(BrainAssets PROPERTIES POSITION_INDEPENDENT_CODE TRUE)
target_link_libraries(THEBRAIN PRIVATE BrainAssets)
target_compile_definitions(THEBRAIN PUBLIC JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(THEBRAIN PRIVATE juce::juce_audio_utils juce::juce_dsp
                      PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
