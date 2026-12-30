#pragma once
#import <AppKit/AppKit.h>
#include "../../common/toolbar.h"

// Convert a shared sRGB palette entry to an AppKit color.
static inline NSColor *TCColor(unsigned rgb) {
    return [NSColor colorWithSRGBRed:(rgb >> 16) / 255.0 green:((rgb >> 8) & 255) / 255.0
                                blue:(rgb & 255) / 255.0 alpha:1];
}

// Flip AppKit's upward Y axis for the shared toolbar calculations.
static inline ToolbarRect TCToolbarRect(NSRect rect) {
    return (ToolbarRect){NSMinX(rect), -NSMaxY(rect), NSMaxX(rect), -NSMinY(rect)};
}

NSScreen *TCScreenAt(NSPoint point);
NSScreen *TCCaptureScreen(NSRect area);
NSPoint TCTipOrigin(NSRect work, NSRect bar, NSRect other, NSRect button, NSSize size);
NSButton *TCButton(NSString *symbol, NSString *hint, id target, SEL action, NSInteger tag);
NSImageView *TCGrip(BOOL cat);

@interface TCBarPanel : NSPanel
@property(weak) NSPanel *otherRow;
@end

TCBarPanel *TCBar(NSSize size, BOOL controls);
