#pragma once
#include <windows.h>

extern DWORD useEnglish;
#define UI(zh, en) (useEnglish ? L##en : L##zh)
#define TICAP_DESCRIPTION UI("TiCap · 截图和录屏", "TiCap · Screenshots and screen recording")
