# test-kit-check: tests the test kit. Runs pfs_test on a small correct plugin
# (must pass) and on copies with one deliberate bug each (the right check must
# fail), so a green result from the kit means something.
#
#   cmake -B build -DJUCE_DIR=/path/to/JUCE && cmake --build build && ctest --test-dir build
cmake_minimum_required(VERSION 3.25)
project(TestKitCheck VERSION 0.1.0)
set(CMAKE_CXX_STANDARD 20)

if(NOT JUCE_DIR)
    message(FATAL_ERROR "Pass -DJUCE_DIR=/path/to/JUCE (any plugin repo's JUCE submodule works)")
endif()
add_subdirectory(${JUCE_DIR} juce)

juce_add_console_app(test_kit_check PRODUCT_NAME "test-kit-check")
target_sources(test_kit_check PRIVATE Main.cpp)
target_include_directories(test_kit_check PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../test")
target_compile_definitions(test_kit_check PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
target_link_libraries(test_kit_check PRIVATE
    juce::juce_audio_processors
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

enable_testing()
add_test(NAME test_kit_check COMMAND test_kit_check)
