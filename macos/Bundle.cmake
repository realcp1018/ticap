# Derive the menu version and bundle metadata from the same clock as Windows.
include("${CMAKE_CURRENT_LIST_DIR}/../cmake/version.cmake")
string(REGEX MATCH "^[0-9]+[.][0-9]+[.][0-9]+" short_version "${version}")
configure_file("${CMAKE_CURRENT_LIST_DIR}/resources/Info.plist.in" "${PLIST}" @ONLY)
