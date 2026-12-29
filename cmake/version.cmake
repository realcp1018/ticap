# Keep the absolute build time and the local development version on the same clock.
string(TIMESTAMP parts "%s;%Y.%m.%d.%H%M%S;%Y;%m%d;%H%M;%S")
list(POP_FRONT parts build_time local_version)
if(RELEASE_VERSION)
    set(version "${RELEASE_VERSION}")
    set(file_version "${version}.0")
    string(REPLACE "." "," numbers "${file_version}")
else()
    # Windows stores four 16-bit words, so split the numeric version into YYYY, MMDD, HHMM, SS.
    set(version "${local_version}")
    set(file_version "${version}")
    list(TRANSFORM parts REPLACE "^0*([0-9]+)$" "\\1")
    list(JOIN parts "," numbers)
endif()

file(CONFIGURE OUTPUT "ticap_version.h" CONTENT [=[
#define TICAP_VERSION "@version@"
#define TICAP_BUILD_TIME "@build_time@"
#define TICAP_LOCAL_VERSION "@local_version@"
#define TICAP_FILE_VERSION "@file_version@"
#define TICAP_VERSION_NUM @numbers@
]=] @ONLY)
