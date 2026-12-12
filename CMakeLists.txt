# pfs_core - shared JUCE module for the Advanced plugins.
#
# Usage from a plugin's CMakeLists.txt, after add_subdirectory(JUCE):
#
#     add_subdirectory(libs/pfs-core)
#     target_link_libraries(MyPlugin PRIVATE pfs_core pfs_core_fonts ...)
#
cmake_minimum_required(VERSION 3.25)

juce_add_module("${CMAKE_CURRENT_LIST_DIR}/modules/pfs_core")

juce_add_binary_data(pfs_core_fonts
    HEADER_NAME PfsFontData.h
    NAMESPACE PfsFontData
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/fonts/SpaceGrotesk-Medium.ttf"
        "${CMAKE_CURRENT_LIST_DIR}/fonts/SpaceGrotesk-Bold.ttf"
        "${CMAKE_CURRENT_LIST_DIR}/fonts/JetBrainsMono-Medium.ttf"
        "${CMAKE_CURRENT_LIST_DIR}/fonts/Audiowide-Regular.ttf"
)
set_target_properties(pfs_core_fonts PROPERTIES POSITION_INDEPENDENT_CODE ON)
