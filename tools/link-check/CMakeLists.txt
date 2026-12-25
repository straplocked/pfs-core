# link-check: tests the track link and the clash detector. It loads a second
# binary (link_probe) into the same process, the way a DAW loads two different
# plugins, to prove that instances see each other across binaries.
#
#   cmake -S tools/link-check -B build-link -DJUCE_DIR=/path/to/JUCE
#   cmake --build build-link && ctest --test-dir build-link --output-on-failure
cmake_minimum_required(VERSION 3.25)
project(LinkCheck VERSION 0.1.0)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT JUCE_DIR)
    message(FATAL_ERROR "Pass -DJUCE_DIR=/path/to/JUCE (any plugin repo's JUCE submodule works)")
endif()
add_subdirectory(${JUCE_DIR} juce)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../.." pfs-core)

set(LINK_CHECK_LIBS pfs_core pfs_core_fonts
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

add_library(link_probe MODULE Probe.cpp)
target_link_libraries(link_probe PRIVATE ${LINK_CHECK_LIBS})
target_compile_definitions(link_probe PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0
    JUCE_STANDALONE_APPLICATION=0 JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
set_target_properties(link_probe PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

juce_add_console_app(link_check PRODUCT_NAME "link-check")
target_sources(link_check PRIVATE Main.cpp)
target_compile_definitions(link_check PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0
    LINK_PROBE_PATH="$<TARGET_FILE:link_probe>")
target_link_libraries(link_check PRIVATE ${LINK_CHECK_LIBS})
add_dependencies(link_check link_probe)

enable_testing()
add_test(NAME link_check COMMAND link_check)
