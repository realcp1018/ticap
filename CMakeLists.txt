cmake_minimum_required(VERSION 3.20)
project(TiCap VERSION 1.4.0 LANGUAGES C CXX)

option(TICAP_DEV_BUILD "Use the local build timestamp as the application version" ON)
option(BUILD_TESTING "Build TiCap regression tests" OFF)

if(TICAP_DEV_BUILD)
    set(TICAP_RELEASE_VERSION "")
else()
    set(TICAP_RELEASE_VERSION "${PROJECT_VERSION}")
endif()

if(WIN32 OR APPLE)
    include(cmake/i18n.cmake)
endif()

if(WIN32)
    if(CMAKE_GENERATOR MATCHES "^Ninja" AND CMAKE_C_COMPILER_ID STREQUAL "MSVC")
        # CMake can misread UTF-8 /showIncludes output as ANSI. Match the first
        # include line in UTF-8, keeping CMake's prefix for other encodings.
        set(probe "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/ticap_includes")
        file(WRITE "${probe}.c" "#include <stddef.h>\n")
        execute_process(COMMAND "${CMAKE_C_COMPILER}" /nologo /showIncludes /Zs "${probe}.c"
                        OUTPUT_FILE "${probe}.log")
        file(STRINGS "${probe}.log" includes ENCODING UTF-8 LIMIT_COUNT 2)
        if(includes MATCHES "(^|;)([^;]+: +)[A-Za-z]:[/\\\\]")
            set(CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_2}")
        endif()
    endif()

    add_executable(ticap WIN32
        windows/main.c
        windows/language.c
        windows/capture/selection.c
        windows/capture/scrolling.c
        windows/capture/screenshot_editor.c
        windows/capture/recording_session.c
        windows/capture/audio_capture.cpp
        windows/capture/mp4_writer.cpp
        windows/capture/recording_files.cpp
        windows/ui/toolbar.c
        windows/ui/toolbar_style.c
        windows/ui/screenshot_tools.c
        windows/ui/tray.c
        windows/ui/record_overlay.c
        windows/ui/capture_result.c
        windows/ui/dialog_controls.c
        windows/settings/settings.c
        windows/settings/hotkeys.c
        windows/install/install.c
        windows/install/dialogs.c
        windows/install/setup.c
        windows/resources/ticap.rc)
    target_compile_features(ticap PRIVATE c_std_17 cxx_std_17)
    target_compile_definitions(ticap PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN)
    add_custom_target(ticap_version
        COMMAND "${CMAKE_COMMAND}" "-DRELEASE_VERSION=${TICAP_RELEASE_VERSION}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/version.cmake"
        BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/ticap_version.h"
        VERBATIM)
    add_dependencies(ticap ticap_version)
    set_source_files_properties(
        windows/ui/tray.c
        windows/settings/settings.c
        windows/install/install.c
        windows/install/setup.c
        windows/resources/ticap.rc
        PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/ticap_version.h")
    target_include_directories(ticap PRIVATE windows)
    target_link_libraries(ticap PRIVATE shell32 user32 gdi32 comctl32 advapi32 version dwmapi msimg32 ole32 mfplat mfreadwrite mfuuid delayimp)
    # Windows Installer owns the UI and embeds the per-user setup actions.
    add_library(ticap_msi MODULE windows/msi/actions.c windows/install/install.c windows/language.c)
    set_target_properties(ticap_msi PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
                          RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    add_dependencies(ticap_msi ticap_version)
    target_compile_features(ticap_msi PRIVATE c_std_17)
    target_compile_definitions(ticap_msi PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN)
    target_include_directories(ticap_msi PRIVATE windows)
    target_link_libraries(ticap_msi PRIVATE msi shell32 user32 advapi32 version ole32)
    if(MSVC)
        set_property(TARGET ticap ticap_msi PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        target_compile_options(ticap PRIVATE "$<$<COMPILE_LANGUAGE:C,CXX>:/utf-8;/W4>" $<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:Release>>:/Os>)
        target_compile_options(ticap_msi PRIVATE $<TARGET_PROPERTY:ticap,COMPILE_OPTIONS>)
        target_link_options(ticap PRIVATE /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll $<$<CONFIG:Release>:/OPT:REF,ICF>)
    endif()
    if(BUILD_TESTING)
        add_executable(ticap_tests tests/windows.c tests/recording.cpp tests/leaks.c
            windows/capture/audio_capture.cpp
            windows/ui/toolbar_style.c
            windows/capture/screenshot_editor.c windows/ui/capture_result.c
            windows/capture/recording_files.cpp)
        # Track production sources included directly by the tests.
        set_source_files_properties(tests/windows.c PROPERTIES
            OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/windows/capture/selection.c;${CMAKE_CURRENT_SOURCE_DIR}/windows/capture/scrolling.c")
        set_source_files_properties(tests/recording.cpp PROPERTIES
            OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/windows/capture/mp4_writer.cpp")
        set_source_files_properties(tests/leaks.c PROPERTIES
            OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/windows/capture/recording_session.c")
        target_compile_features(ticap_tests PRIVATE c_std_17 cxx_std_17)
        target_compile_definitions(ticap_tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN)
        target_include_directories(ticap_tests PRIVATE windows)
        if(MSVC)
            target_link_options(ticap_tests PRIVATE /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll)
        endif()
    endif()
elseif(APPLE)
    add_subdirectory(macos)
endif()

foreach(target ticap ticap_tests ticap_msi)
    if(TARGET ${target})
        target_sources(${target} PRIVATE "${i18n_source}")
        target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    endif()
endforeach()

if(TARGET ticap)
    target_sources(ticap PRIVATE common/stitching.c)
endif()

if(TARGET ticap_tests)
    enable_testing()
    add_executable(ticap_stitching_tests tests/stitching.c common/stitching.c)
    target_compile_features(ticap_stitching_tests PRIVATE c_std_17)
    set_target_properties(ticap_stitching_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
    add_test(NAME stitching COMMAND ticap_stitching_tests)
    target_sources(ticap_tests PRIVATE common/stitching.c)
    set_target_properties(ticap_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests")
    target_compile_options(ticap_tests PRIVATE $<TARGET_PROPERTY:ticap,COMPILE_OPTIONS>)
    target_link_libraries(ticap_tests PRIVATE $<TARGET_PROPERTY:ticap,LINK_LIBRARIES>)
    set(suites selection recording_size editor recording_stop tooltip recording_cleanup
        clipboard recording_output recording_interrupt screenshot_leak scrolling_leak recording_leak)
    foreach(suite IN LISTS suites)
        add_test(NAME ${suite} COMMAND ticap_tests ${suite})
        set_tests_properties(${suite} PROPERTIES TIMEOUT 30)
    endforeach()
    set_tests_properties(recording_leak PROPERTIES TIMEOUT 300)
endif()
