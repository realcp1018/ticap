# English defines the keys and supplies missing translations. Keep it last in the menu.
set(english_file "${PROJECT_SOURCE_DIR}/i18n/en.json")
file(GLOB catalogs CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/i18n/*.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${catalogs})
list(REMOVE_ITEM catalogs "${english_file}")
list(APPEND catalogs "${english_file}")
list(LENGTH catalogs language_count)
list(FIND catalogs "${english_file}" english_index)
file(READ "${english_file}" english)

if(APPLE)
    string(JSON capture_usage GET "${english}" MAC_SCREEN_CAPTURE_USAGE)
    string(REPLACE "&" "&amp;" capture_usage "${capture_usage}")
    string(REPLACE "<" "&lt;" capture_usage "${capture_usage}")
    string(JSON microphone_usage GET "${english}" MAC_MICROPHONE_USAGE)
    string(REPLACE "&" "&amp;" microphone_usage "${microphone_usage}")
    string(REPLACE "<" "&lt;" microphone_usage "${microphone_usage}")
    set(i18n_source "${CMAKE_CURRENT_BINARY_DIR}/ticap_i18n.m")
    set(import "#import <Foundation/Foundation.h>")
    set(type NSString)
    set(prefix "@")
    set(exclude "^WIN_")
else()
    set(i18n_source "${CMAKE_CURRENT_BINARY_DIR}/ticap_i18n.c")
    set(import "#include <windows.h>")
    set(type WCHAR)
    set(prefix L)
    set(exclude "^MAC_")
endif()

string(JSON count LENGTH "${english}")
math(EXPR last "${count} - 1")
foreach(index RANGE ${last})
    string(JSON key MEMBER "${english}" ${index})
    if(NOT key MATCHES "^[A-Z][A-Z0-9_]*$" OR key STREQUAL "LANGUAGE_CODE" OR key STREQUAL "COUNT")
        message(FATAL_ERROR "Invalid translation key: ${key}")
    endif()
    list(APPEND keys "${key}")
    if(NOT key MATCHES "${exclude}" AND NOT key MATCHES "^MAC_(SCREEN_CAPTURE|MICROPHONE)_USAGE$")
        string(APPEND ids "    TC_TEXT_${key},\n")
    endif()
endforeach()

foreach(catalog IN LISTS catalogs)
    get_filename_component(code "${catalog}" NAME_WE)
    file(READ "${catalog}" translations)
    string(JSON count LENGTH "${translations}")
    math(EXPR last "${count} - 1")
    foreach(index RANGE ${last})
        string(JSON key MEMBER "${translations}" ${index})
        if(NOT key IN_LIST keys)
            message(FATAL_ERROR "${code}: unknown translation key ${key}")
        endif()
    endforeach()

    string(APPEND rows "    {\n        ${prefix}\"${code}\",\n")
    foreach(key IN LISTS keys)
        string(JSON original GET "${english}" "${key}")
        string(JSON value ERROR_VARIABLE missing GET "${translations}" "${key}")
        if(missing OR value STREQUAL "")
            if(key STREQUAL "LANGUAGE_NAME" OR code STREQUAL "en")
                message(FATAL_ERROR "${code}: missing translation for ${key}")
            endif()
            message(WARNING "${code}: using English for ${key}")
            set(value "${original}")
        else()
            string(JSON kind TYPE "${translations}" "${key}")
            if(NOT kind STREQUAL "STRING")
                message(FATAL_ERROR "${code}: expected a string for ${key}")
            endif()
        endif()
        string(REGEX MATCHALL "%([0-9]*.|$)" expected "${original}")
        string(REGEX MATCHALL "%([0-9]*.|$)" actual "${value}")
        if(NOT actual STREQUAL expected)
            message(FATAL_ERROR "${code}: format placeholders differ for ${key}")
        endif()
        if(key MATCHES "${exclude}")
            continue()
        endif()

        string(REPLACE "\\" "\\\\" value "${value}")
        string(REPLACE "\"" "\\\"" value "${value}")
        string(REPLACE "\r" "\\r" value "${value}")
        string(REPLACE "\n" "\\n" value "${value}")
        string(REPLACE "\t" "\\t" value "${value}")
        if(APPLE)
            # Shared string arguments are NSString objects when formatted by Foundation.
            string(REPLACE "%s" "%@" value "${value}")
            if(key MATCHES "^MAC_(SCREEN_CAPTURE|MICROPHONE)_USAGE$")
                set(${key} "${value}")
                continue()
            endif()
        endif()
        string(APPEND rows "        ${prefix}\"${value}\",\n")
    endforeach()
    if(APPLE)
        set(strings "${CMAKE_CURRENT_BINARY_DIR}/${code}.lproj/InfoPlist.strings")
        file(CONFIGURE OUTPUT "${strings}" CONTENT [=["NSScreenCaptureUsageDescription" = "@MAC_SCREEN_CAPTURE_USAGE@";
"NSMicrophoneUsageDescription" = "@MAC_MICROPHONE_USAGE@";
]=] @ONLY)
        list(APPEND plist_strings "${strings}")
        string(APPEND localizations "<string>${code}</string>")
    endif()
    string(APPEND rows "    },\n")
endforeach()

file(CONFIGURE OUTPUT "ticap_i18n.h" CONTENT [=[
#pragma once
@import@

enum { TC_LANGUAGE_COUNT = @language_count@, TC_ENGLISH = @english_index@ };
enum {
    TC_TEXT_LANGUAGE_CODE,
@ids@    TC_TEXT_COUNT
};

extern int tcLanguage;
extern @type@ *const tcStrings[TC_LANGUAGE_COUNT][TC_TEXT_COUNT];
#define UI(key) (tcStrings[tcLanguage][TC_TEXT_##key])
]=] @ONLY)

file(CONFIGURE OUTPUT "${i18n_source}" CONTENT [=[
#include "ticap_i18n.h"

int tcLanguage = TC_ENGLISH;
@type@ *const tcStrings[TC_LANGUAGE_COUNT][TC_TEXT_COUNT] = {
@rows@};
]=] @ONLY)
