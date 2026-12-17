# ui-bench: measures how much CPU a plugin's editor costs while it animates.
#
#   cmake -B build -DJUCE_DIR=/path/to/JUCE && cmake --build build --config Release
#   build/ui_bench_artefacts/Release/ui-bench "/path/Plugin.vst3" [seconds] [width height]
#
# Run it once normally and once with the plugin's *_DISABLE_OPENGL=1 set to
# compare GPU and software painting.
cmake_minimum_required(VERSION 3.25)
project(UIBench VERSION 0.1.0)
set(CMAKE_CXX_STANDARD 20)

if(NOT JUCE_DIR)
    message(FATAL_ERROR "Pass -DJUCE_DIR=/path/to/JUCE (any plugin repo's JUCE submodule works)")
endif()
add_subdirectory(${JUCE_DIR} juce)

juce_add_gui_app(ui_bench PRODUCT_NAME "ui-bench")
target_sources(ui_bench PRIVATE Main.cpp)
target_compile_definitions(ui_bench PRIVATE
    JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_AU=0
    JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JUCE_APPLICATION_NAME_STRING="ui-bench"
    JUCE_APPLICATION_VERSION_STRING="0.1.0")
target_link_libraries(ui_bench PRIVATE
    juce::juce_audio_utils juce::juce_audio_processors juce::juce_gui_extra
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
