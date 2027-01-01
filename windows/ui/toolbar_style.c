#include "toolbar_style.h"

// Older Windows builds black out excluded windows instead of omitting them.
BOOL excludeFromCapture(HWND hwnd) {
    OSVERSIONINFOW version = {.dwOSVersionInfoSize = sizeof(version)};
    LONG (WINAPI *getVersion)(OSVERSIONINFOW *) = (LONG (WINAPI *)(OSVERSIONINFOW *))
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    return getVersion && !getVersion(&version) && version.dwBuildNumber >= 19041 &&
           SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);
}

// Use the same distance for the outer edge and the inset stroke, in device pixels.
static void roundCorners(DWORD *pixels, int w, int h, double radius, double rim) {
    for (int y = 0; y < h; ++y) {
        double dy = min(y, h - 1 - y) + 0.5;
        for (int x = 0; x < w; ++x, ++pixels) {
            double dx = min(x, w - 1 - x) + 0.5;
            double depth = min(dx, dy);
            if (dx < radius && dy < radius) {
                double a = radius - dx, b = radius - dy;
                depth = radius - sqrt(a * a + b * b);
            }
            if (depth >= rim + 0.5) {
                *pixels |= 0xff000000;
            } else if (depth <= -0.5) {
                *pixels = 0;
            } else {
                // Store premultiplied BGRA so neither light nor dark desktops leave a fringe.
                double alpha = min(1.0, depth + 0.5);
                double inner = max(0.0, depth + 0.5 - rim);
                BYTE *bgra = (BYTE *)pixels;
                for (int c = 0; c < 3; ++c) {
                    int mint = (BAR_MINT >> (8 * c)) & 255;
                    bgra[c] = (BYTE)(bgra[c] * inner + mint * (alpha - inner) + 0.5);
                }
                bgra[3] = (BYTE)(255 * alpha + 0.5);
            }
        }
    }
}

// Blend the hint over the frozen selection or publish a per-pixel alpha window.
void compositeBar(HDC content, HWND window, HDC target, RECT bounds, double radius, double rim, BYTE opacity) {
    int w = bounds.right - bounds.left, h = bounds.bottom - bounds.top;
    BITMAP source;
    if (w <= 0 || h <= 0 || !GetObjectW(GetCurrentObject(content, OBJ_BITMAP), sizeof(source), &source))
        return;
    BITMAPINFO info = {.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB}};
    void *pixels;
    HBITMAP image = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, &pixels, NULL, 0);
    HDC dc = CreateCompatibleDC(NULL);
    if (dc && image && SelectObject(dc, image)) {
        SetMapMode(content, MM_TEXT);
        SetStretchBltMode(dc, HALFTONE);
        SetBrushOrgEx(dc, 0, 0, NULL);
        StretchBlt(dc, 0, 0, w, h, content, 0, 0, source.bmWidth, source.bmHeight, SRCCOPY);
        GdiFlush();
        roundCorners(pixels, w, h, radius, rim);
        BLENDFUNCTION blend = {AC_SRC_OVER, 0, opacity, AC_SRC_ALPHA};
        if (window) {
            POINT origin = {0, 0};
            SIZE size = {w, h};
            UpdateLayeredWindow(window, NULL, NULL, &size, dc, &origin, 0, &blend, ULW_ALPHA);
        } else
            AlphaBlend(target, bounds.left, bounds.top, w, h, dc, 0, 0, w, h, blend);
    }
    if (dc)
        DeleteDC(dc);
    if (image)
        DeleteObject(image);
}
