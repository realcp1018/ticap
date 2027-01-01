#pragma once
#include <windows.h>

enum { SHOT_NONE, SHOT_MOSAIC, SHOT_RECT, SHOT_ELLIPSE, SHOT_ARROW, SHOT_TEXT };
enum { SHOT_TOOL_CHANGED = 100, SHOT_UNDO, SHOT_CANCEL, SHOT_COPY };

typedef struct {
    int kind, size, grain;
    COLORREF color;
} ShotTool;

// Anchor both rows to one monitor, using the selection window's coordinates.
BOOL showScreenshotTools(HWND parent, RECT area);
void positionScreenshotTools(const RECT *area);
void hideScreenshotOptions(void);
void closeScreenshotTools(void);
void enableScreenshotUndo(BOOL enabled);

// Return physical pixel sizes so a drawn mark keeps its original scale.
ShotTool screenshotTool(void);
void selectScreenshotText(ShotTool tool);
BOOL deselectScreenshotTool(void);
