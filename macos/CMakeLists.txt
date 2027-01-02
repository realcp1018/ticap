set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0")
enable_language(OBJC)

set(capture_sources
    capture/Desktop.m
    capture/Selector.m
    capture/Scrolling.m
    capture/Editor.m
    capture/RecordingFiles.m
    ui/Toolbar.m
    ui/ScreenshotTools.m)
add_executable(ticap MACOSX_BUNDLE main.m ${capture_sources} ${plist_strings}
    capture/Recorder.m
    ui/StatusMenu.m
    ui/Controls.m
    settings/Hotkeys.m
    settings/Preferences.m
    resources/TiCap.icns)
if(BUILD_TESTING)
    # The tests include Selector.m and Recorder.m with synthetic display inputs.
    list(REMOVE_ITEM capture_sources capture/Selector.m)
    add_executable(ticap_tests ../tests/macos.m ../tests/macos_capture.m ../tests/macos_leaks.m ${capture_sources})
    target_include_directories(ticap_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
set_source_files_properties(resources/TiCap.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
foreach(strings IN LISTS plist_strings)
    get_filename_component(directory "${strings}" DIRECTORY)
    get_filename_component(lproj "${directory}" NAME)
    set_source_files_properties("${strings}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/${lproj}")
endforeach()
set_target_properties(ticap PROPERTIES OUTPUT_NAME TiCap
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/resources/Info.plist.in")
target_include_directories(ticap PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(ticap PRIVATE -fobjc-arc -fblocks -Wall -Wextra -Wno-unused-parameter
    $<$<CONFIG:Release>:-Os>)
target_link_libraries(ticap PRIVATE objc
    "-framework AppKit" "-framework Foundation" "-framework Carbon" "-framework CoreFoundation"
    "-framework CoreGraphics" "-framework CoreImage" "-framework CoreMedia"
    "-framework CoreVideo" "-framework AVFoundation" "-framework ScreenCaptureKit"
    "-framework ServiceManagement" "-framework QuartzCore")
# Stamp and sign after all resources are in place, including on incremental builds.
add_custom_target(ticap_bundle ALL
    COMMAND "${CMAKE_COMMAND}" "-DRELEASE_VERSION=${TICAP_RELEASE_VERSION}"
            "-DPLIST=$<TARGET_BUNDLE_DIR:ticap>/Contents/Info.plist"
            "-Dlocalizations=${localizations}" "-Dcapture_usage=${capture_usage}"
            "-Dmicrophone_usage=${microphone_usage}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Bundle.cmake"
    DEPENDS ticap
    VERBATIM)
if(CMAKE_HOST_APPLE)
    add_custom_command(TARGET ticap_bundle POST_BUILD
        COMMAND /usr/bin/codesign --force --sign - "$<TARGET_BUNDLE_DIR:ticap>"
        VERBATIM)
endif()
