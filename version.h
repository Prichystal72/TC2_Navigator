// Single place for the version number (used by TC2_navigator.c and app_icon.rc)
#define TCN_VER_MAJOR 5
#define TCN_VER_MINOR 4
#define TCN_VER_PATCH 0
#define TCN_VER_STR   "5.4.0"
#define TCN_VER_DATE  "2026-12-07"

// build number: increased by build32.bat / build64.bat on every build
#include "build_number.h"
#define TCN_STR2(x)   #x
#define TCN_STR(x)    TCN_STR2(x)
#define TCN_FULL_STR  TCN_VER_STR " build " TCN_STR(TCN_BUILD)
