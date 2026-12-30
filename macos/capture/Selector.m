#import "TiCap.h"

// Keep the drag in global screen coordinates and clip it to the virtual desktop.
NSRect TCDragSelection(NSPoint start, NSPoint end, NSRect desktop) {
    NSRect rect = NSMakeRect(MIN(start.x, end.x), MIN(start.y, end.y), fabs(end.x - start.x), fabs(end.y - start.y));
    return NSIntersectionRect(NSIntegralRect(rect), desktop);
}

@interface TCOverlay : NSWindow
@end

@implementation TCOverlay
// A borderless overlay needs keyboard focus for selection shortcuts and text entry.
- (BOOL)canBecomeKeyWindow { return YES; }

// Cover the menu bar and Dock as part of the frozen display.
- (NSRect)constrainFrameRect:(NSRect)rect toScreen:(NSScreen *)screen { return rect; }
@end

@interface TCSelector ()
@property(strong) NSMutableArray<NSWindow *> *windows;
@property(strong) NSArray<TCDisplay *> *displays;
@property(strong) TCEditor *editor;
@property(strong) NSCursor *brushCursor;
@property(strong) id keys;
@property NSPoint start;
@property NSRect area;
@property BOOL recording, dragging;
- (void)redraw;
- (void)selectArea:(NSRect)area region:(BOOL)region;
@end

@interface TCCanvas : NSView
@property(weak) TCSelector *selector;
@property(strong) TCDisplay *display;
@end

@implementation TCCanvas

// Start a drag on the first press even when another display owns keyboard focus.
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }

// Limit the brush cursor to the part of the selection on this display.
- (void)resetCursorRects {
    TCSelector *selector = self.selector;
    if (!selector.brushCursor) {
        [self addCursorRect:self.bounds cursor:NSCursor.crosshairCursor];
        return;
    }
    NSRect frame = self.display.frame;
    NSRect local = NSOffsetRect(selector.area, -frame.origin.x, -frame.origin.y);
    NSRect cut = NSIntersectionRect(local, self.bounds);
    if (!NSIsEmptyRect(cut))
        [self addCursorRect:cut cursor:selector.brushCursor];
}

// Draw only the preview decorations into the window, never into the output image.
- (void)drawRect:(NSRect)dirty {
    TCSelector *selector = self.selector;
    NSRect frame = self.display.frame, area = selector.area;
    [self.display.image drawInRect:self.bounds];
    NSRect local = NSOffsetRect(area, -frame.origin.x, -frame.origin.y);
    NSBezierPath *shade = [NSBezierPath bezierPathWithRect:self.bounds];
    NSRect cut = NSIntersectionRect(local, self.bounds);
    if (!NSIsEmptyRect(cut))
        [shade appendBezierPathWithRect:cut];
    shade.windingRule = NSWindingRuleEvenOdd;
    [[NSColor colorWithWhite:0 alpha:0.5] setFill];
    [shade fill];
    if (!NSIsEmptyRect(cut)) {
        if (selector.editor) {
            [NSGraphicsContext saveGraphicsState];
            NSRectClip(cut);
            CGContextTranslateCTM(NSGraphicsContext.currentContext.CGContext, local.origin.x, local.origin.y);
            [selector.editor draw];
            [NSGraphicsContext restoreGraphicsState];
        }
        [NSColor.systemMintColor setStroke];
        [NSBezierPath strokeRect:NSInsetRect(local, 0.5, 0.5)];
    } else if (NSIsEmptyRect(area) && self.window.isKeyWindow) {
        NSString *text = selector.recording ?
            TCLabel(@"框选录屏  ·  Return 当前屏幕录屏  ·  ⌥Return 所有屏幕录屏  ·  Esc 取消",
                    @"Drag to record  ·  Return current screen  ·  ⌥Return all screens  ·  Esc cancel") :
            TCLabel(@"框选截图  ·  Return 选中当前屏幕  ·  ⌥Return 选中所有屏幕  ·  Esc 取消",
                    @"Drag to select  ·  Return current screen  ·  ⌥Return all screens  ·  Esc cancel");
        NSDictionary *style = @{NSFontAttributeName:[NSFont systemFontOfSize:14],
                                NSForegroundColorAttributeName:NSColor.whiteColor};
        NSSize size = [text sizeWithAttributes:style];
        NSRect box = NSMakeRect(NSMidX(self.bounds) - size.width / 2 - 16, NSMaxY(self.bounds) - 88,
                                size.width + 32, size.height + 18);
        [[NSColor colorWithRed:0.18 green:0.24 blue:0.32 alpha:0.98] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:box xRadius:12 yRadius:12] fill];
        [text drawAtPoint:NSMakePoint(box.origin.x + 16, box.origin.y + 9) withAttributes:style];
    }
}

// Begin either a new rectangle or a gesture in the locked screenshot.
- (void)mouseDown:(NSEvent *)event {
    TCSelector *selector = self.selector;
    NSPoint point = [self.window convertPointToScreen:event.locationInWindow];
    selector.start = point;
    selector.dragging = YES;
    if (selector.editor)
        [selector.editor mouseDown:point view:self];
}

// Normalize reverse drags in global screen coordinates, even across monitor boundaries.
- (void)updateDrag:(NSEvent *)event finished:(BOOL)finished {
    TCSelector *selector = self.selector;
    if (!selector.dragging)
        return;
    selector.dragging = !finished;
    NSPoint point = [self.window convertPointToScreen:event.locationInWindow];
    if (selector.editor) {
        if (selector.brushCursor)
            [(NSPointInRect(point, selector.area) ? selector.brushCursor : NSCursor.arrowCursor) set];
        [selector.editor drag:point shift:(event.modifierFlags & NSEventModifierFlagShift) != 0 finished:finished];
        return;
    }
    selector.area = TCDragSelection(selector.start, point, TCDesktopBounds());
    if (finished && !NSIsEmptyRect(selector.area))
        [selector selectArea:selector.area region:YES];
    else
        [selector redraw];
}

// Update the live selection or annotation.
- (void)mouseDragged:(NSEvent *)event { [self updateDrag:event finished:NO]; }

// Lock the chosen region or commit the current gesture.
- (void)mouseUp:(NSEvent *)event { [self updateDrag:event finished:YES]; }

// Right-click exits capture immediately.
- (void)rightMouseDown:(NSEvent *)event { [self.selector cancel]; }
@end

@implementation TCSelector

// Center the black and white rims on the actual brush boundary.
- (void)updateBrushCursor:(CGFloat)size {
    CGFloat side = size ? size + 2 : 0;
    if (self.brushCursor.image.size.width == side)
        return;
    if (size) {
        NSImage *image = [NSImage imageWithSize:NSMakeSize(side, side) flipped:NO drawingHandler:^BOOL(NSRect rect) {
            CGContextRef dc = NSGraphicsContext.currentContext.CGContext;
            CGContextSetLineWidth(dc, 1);
            CGContextSetGrayStrokeColor(dc, 0, 1);
            CGContextStrokeEllipseInRect(dc, NSInsetRect(rect, 0.5, 0.5));
            CGContextSetGrayStrokeColor(dc, 1, 1);
            CGContextStrokeEllipseInRect(dc, NSInsetRect(rect, 1.5, 1.5));
            return YES;
        }];
        self.brushCursor = [[NSCursor alloc] initWithImage:image hotSpot:NSMakePoint(side / 2, side / 2)];
    } else {
        self.brushCursor = nil;
    }
    for (NSWindow *window in self.windows)
        [window invalidateCursorRectsForView:window.contentView];
}

// Refresh all intersecting views in one AppKit drawing cycle.
- (void)redraw {
    for (NSWindow *window in self.windows)
        window.contentView.needsDisplay = YES;
}

// Remove event monitors before releasing the windows that own the text field.
- (void)close {
    if (self.keys)
        [NSEvent removeMonitor:self.keys];
    self.keys = nil;
    [self.editor close];
    self.editor = nil;
    for (NSWindow *window in self.windows)
        [window orderOut:nil];
    self.windows = nil;
    self.displays = nil;
}

// Exit without touching the clipboard.
- (void)cancel {
    [self close];
    self.completed(nil);
}

// Accept text first, then deliver an image on the next confirmation.
- (void)confirm:(BOOL)button {
    if ([self.editor finishText] && !button)
        return;
    NSImage *image = self.editor.image;
    [self close];
    self.completed(image);
}

// Start video directly or attach the screenshot editor to a frozen region.
- (void)selectArea:(NSRect)area region:(BOOL)region {
    self.dragging = NO;
    if (self.recording) {
        if (TCRecordingSize(self.displays, area).width == 0) {
            self.area = NSZeroRect;
            [self redraw];
            NSBeep();
            return;
        }
        [self close];
        self.selected(area, region);
        return;
    }
    self.area = area;
    self.editor = [[TCEditor alloc] initWithArea:area displays:self.displays];
    if (!self.editor.image) {
        [self cancel];
        NSBeep();
        return;
    }
    __weak TCSelector *weakSelf = self;
    self.editor.changed = ^{ [weakSelf redraw]; };
    self.editor.brushChanged = ^(CGFloat size) { [weakSelf updateBrushCursor:size]; };
    self.editor.action = ^(TCTool tool) {
        if (tool == TCCopy)
            [weakSelf confirm:YES];
        else if (tool == TCCancel)
            [weakSelf cancel];
    };
    [self.editor showToolsOn:TCScreenAt(NSEvent.mouseLocation)];
    [self redraw];
}

// Keep input-method composition and text undo in the native field editor.
- (BOOL)handleKey:(NSEvent *)event {
    if (event.type == NSEventTypeFlagsChanged) {
        if (self.dragging && self.editor.tool == TCArrow)
            [self.editor drag:NSEvent.mouseLocation shift:(event.modifierFlags & NSEventModifierFlagShift) != 0 finished:NO];
        return NO;
    }
    NSText *input = [NSApp.keyWindow.firstResponder isKindOfClass:NSTextView.class] ?
        (NSText *)NSApp.keyWindow.firstResponder : nil;
    if (input && [(NSTextView *)input hasMarkedText])
        return NO;
    if (event.keyCode == 53) {
        if (!event.isARepeat) {
            if (self.editor) {
                [self.editor close];
                self.editor = nil;
                self.dragging = NO;
                self.area = NSZeroRect;
                [self redraw];
            } else {
                [self cancel];
            }
        }
        return YES;
    }
    if (event.keyCode == 36 || event.keyCode == 76) {
        if (input && (event.modifierFlags & NSEventModifierFlagShift))
            return NO;
        if (!event.isARepeat) {
            if (self.editor)
                [self confirm:NO];
            else
                [self selectArea:(event.modifierFlags & NSEventModifierFlagOption) ?
                    TCDesktopBounds() : TCScreenAt(NSEvent.mouseLocation).frame region:NO];
        }
        return YES;
    }
    if (!input && self.editor && (event.modifierFlags & NSEventModifierFlagCommand) &&
        [event.charactersIgnoringModifiers.lowercaseString isEqualToString:@"z"]) {
        [self.editor undo];
        return YES;
    }
    return NO;
}

// A separate borderless window per screen respects separate Spaces and Retina scales.
- (void)show:(NSArray<TCDisplay *> *)displays recording:(BOOL)recording {
    self.displays = displays;
    self.recording = recording;
    self.windows = [NSMutableArray array];
    [NSApp activate];
    NSWindow *key = nil;
    NSPoint mouse = NSEvent.mouseLocation;
    for (TCDisplay *display in displays) {
        TCOverlay *window = [[TCOverlay alloc] initWithContentRect:display.frame styleMask:NSWindowStyleMaskBorderless
            backing:NSBackingStoreBuffered defer:NO];
        window.level = NSScreenSaverWindowLevel;
        window.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
        window.releasedWhenClosed = NO;
        window.hasShadow = NO;
        TCCanvas *view = [[TCCanvas alloc] initWithFrame:window.contentView.bounds];
        view.selector = self;
        view.display = display;
        window.contentView = view;
        [window setFrame:display.frame display:NO];
        [window orderFrontRegardless];
        [self.windows addObject:window];
        if (NSPointInRect(mouse, display.frame))
            key = window;
    }
    [key ?: self.windows.firstObject makeKeyAndOrderFront:nil];
    __weak TCSelector *weakSelf = self;
    self.keys = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown | NSEventMaskFlagsChanged
        handler:^NSEvent *(NSEvent *event) {
        return [weakSelf handleKey:event] ? nil : event;
    }];
}
@end
