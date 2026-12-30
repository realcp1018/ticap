#pragma once
#import <AppKit/AppKit.h>
#include "../../common/toolbar.h"

// Flip AppKit's upward Y axis for the shared toolbar calculations.
static inline ToolbarRect TCToolbarRect(NSRect rect) {
    return (ToolbarRect){NSMinX(rect), -NSMaxY(rect), NSMaxX(rect), -NSMinY(rect)};
}

NSScreen *TCScreenAt(NSPoint point);
NSScreen *TCCaptureScreen(NSRect area);
NSPoint TCTipOrigin(NSRect work, NSRect bar, NSRect other, NSRect button, NSSize size);
NSButton *TCButton(NSString *symbol, NSString *hint, id target, SEL action, NSInteger tag);
NSView *TCGrip(void);

@interface TCBarPanel : NSPanel
@property(weak) NSPanel *otherRow;
@end

TCBarPanel *TCBar(NSSize size);
