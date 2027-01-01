#import "Selector.h"
#import "Desktop.h"
#import "Editor.h"
#import "Recorder.h"
#import "Scrolling.h"
#import "TiCap.h"
#import "ui/Toolbar.h"
#include "../../common/selection.h"

// Keep the drag in global screen coordinates and clip it to the virtual desktop.
NSRect TCDragSelection(NSPoint start, NSPoint end, NSRect desktop) {
    NSRect rect = NSMakeRect(MIN(start.x, end.x), MIN(start.y, end.y), fabs(end.x - start.x), fabs(end.y - start.y));
    return NSIntersectionRect(NSIntegralRect(rect), desktop);
}

// Rotate the system's double arrow for the two diagonal pairs of corners.
static NSCursor *TCResizeCursor(int edge) {
    if (edge == EDGE_LEFT || edge == EDGE_RIGHT)
        return NSCursor.resizeLeftRightCursor;
    if (edge == EDGE_TOP || edge == EDGE_BOTTOM)
        return NSCursor.resizeUpDownCursor;
    static NSCursor *diagonal[2];
    BOOL down = edge == (EDGE_LEFT | EDGE_TOP) || edge == (EDGE_RIGHT | EDGE_BOTTOM);
    if (!diagonal[down]) {
        NSImage *arrow = NSCursor.resizeLeftRightCursor.image;
        NSImage *image = [NSImage imageWithSize:NSMakeSize(32, 32) flipped:NO drawingHandler:^BOOL(NSRect rect) {
            NSAffineTransform *transform = [NSAffineTransform transform];
            [transform translateXBy:16 yBy:16];
            [transform rotateByDegrees:down ? -45 : 45];
            [transform concat];
            [arrow drawAtPoint:NSMakePoint(-arrow.size.width / 2, -arrow.size.height / 2)
                      fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1];
            return YES;
        }];
        diagonal[down] = [[NSCursor alloc] initWithImage:image hotSpot:NSMakePoint(16, 16)];
    }
    return diagonal[down];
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
@property(strong) TCScrolling *scrolling;
@property(strong) NSCursor *brushCursor;
@property(strong) id keys;
@property NSPoint start;
@property NSRect area;
@property int resizeEdge;
@property BOOL recording, dragging, tooSmall;
- (void)redraw;
- (void)selectArea:(NSRect)area region:(BOOL)region;
@end

@interface TCCanvas : NSView
@property(weak) TCSelector *selector;
@property(strong) TCDisplay *display;
@property(strong) NSButton *closeButton;
@property(copy) NSArray<NSString *> *hint;
@property NSRect hintBounds;
@end

@implementation TCCanvas

// Start a drag on the first press even when another display owns keyboard focus.
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }

// Use the same cancellation path as a right-click on the canvas.
- (void)cancelSelection:(NSButton *)sender { [self.selector cancel]; }

// Use the same spacing to measure and draw the prompt, key caps and descriptions.
- (CGFloat)layoutHint:(NSRect)box {
    CGFloat x = NSMinX(box) + HINT_PADDING;
    for (NSUInteger i = 0; i < self.hint.count; ++i) {
        NSString *text = self.hint[i];
        BOOL key = i % 2;
        if (key && (i > 1 || self.hint.firstObject.length))
            x += 16;
        NSFont *font = [NSFont systemFontOfSize:key ? 12 : 14 weight:i ? NSFontWeightRegular : NSFontWeightSemibold];
        NSDictionary *style = @{NSFontAttributeName:font,
                                NSForegroundColorAttributeName:TCColor(key || !i ? BAR_TEXT : BAR_MUTED)};
        NSSize size = [text sizeWithAttributes:style];
        CGFloat width = ceil(size.width) + (key ? 12 : 0);
        if (!NSIsEmptyRect(box)) {
            if (key) {
                [TCColor(BAR_HOVER) setFill];
                NSRect cap = NSMakeRect(x, NSMinY(box) + 8, width, 22);
                [[NSBezierPath bezierPathWithRoundedRect:cap xRadius:6 yRadius:6] fill];
            }
            [text drawAtPoint:NSMakePoint(x + (key ? 6 : 0), round(NSMidY(box) - size.height / 2)) withAttributes:style];
        }
        x += width;
    }
    return x - NSMinX(box) + HINT_PADDING + HINT_CLOSE_WIDTH;
}

// Use a native button so a press on the cross never begins a drag on the canvas.
- (void)prepareHint {
    BOOL recording = self.selector.recording;
    NSString *prompt = recording ? UI(DRAG_TO_RECORD) : UI(DRAG_TO_SELECT);
    NSString *current = recording ? UI(RECORD_CURRENT_SCREEN) : UI(SELECT_CURRENT_SCREEN);
    NSString *all = recording ? UI(RECORD_ALL_SCREENS) : UI(SELECT_ALL_SCREENS);
    NSString *cancel = UI(RIGHT_CLICK_CANCEL);
    self.hint = @[prompt, @"Return", current, @"⌥Return", all, @"Esc", cancel];
    CGFloat width = [self layoutHint:NSZeroRect];
    if (width > NSWidth(self.bounds)) {
        self.hint = @[prompt, @"Esc", cancel];
        width = [self layoutHint:NSZeroRect];
        if (width > NSWidth(self.bounds)) {
            self.hint = @[@"", @"Esc", cancel];
            width = [self layoutHint:NSZeroRect];
        }
    }
    self.hintBounds = NSMakeRect(round(NSMidX(self.bounds) - width / 2), NSMaxY(self.bounds) - 88, width, TOOLBAR_HEIGHT);
    NSString *label = recording ? UI(MAC_CANCEL_RECORDING) : UI(CANCEL_SCREENSHOT);
    NSImage *icon = [NSImage imageWithSystemSymbolName:@"xmark" accessibilityDescription:label];
    self.closeButton = [NSButton buttonWithImage:icon target:self action:@selector(cancelSelection:)];
    self.closeButton.bordered = NO;
    self.closeButton.contentTintColor = TCColor(BAR_MUTED);
    self.closeButton.frame = NSMakeRect(NSMaxX(self.hintBounds) - HINT_CLOSE_WIDTH, NSMinY(self.hintBounds),
                                       HINT_CLOSE_WIDTH, TOOLBAR_HEIGHT);
    [self.closeButton addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect
        options:NSTrackingMouseEnteredAndExited | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect
        owner:self userInfo:nil]];
    self.closeButton.hidden = YES;
    [self addSubview:self.closeButton];
}

// Highlight only the close button while the pointer is over it.
- (void)mouseEntered:(NSEvent *)event { self.closeButton.contentTintColor = TCColor(BAR_RED); }

// Restore the neutral close icon after the pointer leaves.
- (void)mouseExited:(NSEvent *)event { self.closeButton.contentTintColor = TCColor(BAR_MUTED); }

// Keep the button and the painted hint on the same display and out of the editor.
- (void)viewWillDraw {
    BOOL hidden = !self.window.isKeyWindow || !NSIsEmptyRect(self.selector.area);
    if (self.closeButton.hidden != hidden) {
        self.closeButton.contentTintColor = TCColor(BAR_MUTED);
        self.closeButton.hidden = hidden;
        [self.window invalidateCursorRectsForView:self];
    }
    [super viewWillDraw];
}

// Limit the brush cursor to the part of the selection on this display.
- (void)resetCursorRects {
    TCSelector *selector = self.selector;
    NSRect frame = self.display.frame;
    NSRect local = NSOffsetRect(selector.area, -frame.origin.x, -frame.origin.y);
    if (!selector.brushCursor) {
        [self addCursorRect:self.bounds cursor:NSCursor.crosshairCursor];
        if (!self.closeButton.hidden)
            [self addCursorRect:self.closeButton.frame cursor:NSCursor.pointingHandCursor];
    } else {
        NSRect cut = NSIntersectionRect(local, self.bounds);
        if (!NSIsEmptyRect(cut))
            [self addCursorRect:cut cursor:selector.brushCursor];
    }
    if (selector.editor) {
        for (int i = 0; i < SELECTION_EDGE_COUNT; ++i) {
            int edge = selectionEdges[i];
            ToolbarRect r = selectionEdgeRect(TCToolbarRect(local), edge, EDGE_REACH);
            NSRect hit = NSIntersectionRect(NSMakeRect(r.left, -r.bottom, r.right - r.left, r.bottom - r.top), self.bounds);
            if (!NSIsEmptyRect(hit))
                [self addCursorRect:hit cursor:TCResizeCursor(edge)];
        }
    }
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
            [selector.editor drawInArea:area window:self.window];
            [NSGraphicsContext restoreGraphicsState];
        }
        [TCColor(BAR_MINT) setStroke];
        [NSBezierPath strokeRect:NSInsetRect(local, 0.5, 0.5)];
    } else if (!self.closeButton.hidden) {
        NSRect box = self.hintBounds;
        NSBezierPath *bar = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(box, 0.5, 0.5)
                                                           xRadius:TOOLBAR_RADIUS - 0.5 yRadius:TOOLBAR_RADIUS - 0.5];
        [TCColor(BAR_NAVY) setFill];
        [bar fill];
        [TCColor(BAR_MINT) setStroke];
        [bar stroke];
        if (selector.tooSmall) {
            NSString *hint = UI(REGION_TOO_SMALL);
            NSDictionary *style = @{NSFontAttributeName:[NSFont systemFontOfSize:14], NSForegroundColorAttributeName:TCColor(BAR_TEXT)};
            NSSize size = [hint sizeWithAttributes:style];
            [hint drawAtPoint:NSMakePoint(round(NSMidX(box) - (HINT_CLOSE_WIDTH + size.width) / 2),
                                          round(NSMidY(box) - size.height / 2)) withAttributes:style];
        } else
            [self layoutHint:box];
    }
    if (selector.editor && !selector.resizeEdge) {
        for (int i = 0; i < SELECTION_EDGE_COUNT; ++i) {
            ToolbarPoint p = selectionHandle(TCToolbarRect(local), selectionEdges[i]);
            NSRect grip = NSMakeRect(floor(p.x) - HANDLE_SIZE / 2, floor(-p.y) - HANDLE_SIZE / 2,
                                     HANDLE_SIZE, HANDLE_SIZE);
            [TCColor(BAR_NAVY) setFill];
            NSRectFill(grip);
            [TCColor(BAR_MINT) setFill];
            NSRectFill(NSInsetRect(grip, 1, 1));
        }
    }
}

// Route the field editor's outer rim to the canvas, including during text entry.
- (NSView *)hitTest:(NSPoint)point {
    NSView *hit = [super hitTest:point];
    if (hit && hit != self && [self.selector.editor fieldBorderAt:[self.window convertPointToScreen:point]])
        return self;
    return hit;
}

// Show editable text bounds without starting a gesture.
- (void)mouseMoved:(NSEvent *)event {
    if (self.selector.editor.tool == TCText && !self.selector.dragging) {
        NSPoint p = [self.window convertPointToScreen:event.locationInWindow];
        [self.selector.editor hoverTextAt:p];
        int edge = selectionEdgeAt(TCToolbarRect(self.selector.area), p.x, -p.y, EDGE_REACH);
        if (edge)
            [TCResizeCursor(edge) set];
    }
}

// Begin either a new rectangle or a gesture in the locked screenshot.
- (void)mouseDown:(NSEvent *)event {
    TCSelector *selector = self.selector;
    NSPoint point = [self.window convertPointToScreen:event.locationInWindow];
    if (selector.tooSmall) {
        selector.tooSmall = NO;
        [selector redraw];
    }
    selector.start = point;
    selector.dragging = YES;
    if (selector.editor) {
        selector.resizeEdge = selectionEdgeAt(TCToolbarRect(selector.area), point.x, -point.y, EDGE_REACH);
        if (selector.resizeEdge) {
            [selector.editor beginResize];
            [TCResizeCursor(selector.resizeEdge) set];
            [selector redraw];
        } else {
            [selector.editor mouseDown:point view:self];
        }
    }
}

// Normalize reverse drags in global screen coordinates, even across monitor boundaries.
- (void)updateDrag:(NSEvent *)event finished:(BOOL)finished {
    TCSelector *selector = self.selector;
    if (!selector.dragging)
        return;
    selector.dragging = !finished;
    NSPoint point = [self.window convertPointToScreen:event.locationInWindow];
    if (selector.resizeEdge) {
        ToolbarRect r = resizeSelection(TCToolbarRect(selector.editor.area), selector.resizeEdge,
                                        (ToolbarPoint){selector.start.x, -selector.start.y},
                                        (ToolbarPoint){point.x, -point.y}, TCToolbarRect(TCDesktopBounds()));
        selector.area = NSMakeRect(r.left, -r.bottom, r.right - r.left, r.bottom - r.top);
        if (finished) {
            selector.resizeEdge = 0;
            [selector.editor resizeTo:selector.area];
            if (!selector.editor.image) {
                [selector cancel];
                return;
            }
        } else {
            [TCResizeCursor(selector.resizeEdge) set];
        }
        [selector redraw];
        return;
    }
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
    if (self.editor && !self.editor.image) {
        [self cancel];
        return;
    }
    for (NSWindow *window in self.windows) {
        window.contentView.needsDisplay = YES;
        if (!self.recording && !self.dragging)
            [window invalidateCursorRectsForView:window.contentView];
    }
}

// Remove event monitors before releasing the windows that own the text field.
- (void)close {
    [self.scrolling close];
    self.scrolling = nil;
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

// Only the scrolling controls may stay visible while another application has focus.
- (void)resignActive {
    if (!self.scrolling)
        [self cancel];
}

// Replace the frozen canvases with a live view while retaining selection shortcuts.
- (void)beginScrolling {
    TCDisplay *target = nil;
    for (TCDisplay *display in self.displays)
        if (NSContainsRect(display.frame, self.area))
            target = display;
    if (!target) {
        [self close];
        self.completed(nil, NSZeroRect, TCError(UI(SCROLL_SINGLE_DISPLAY)));
        return;
    }
    TCScreenshotTools *tools = self.editor.tools;
    self.editor = nil;
    NSWindow *border = self.windows[[self.displays indexOfObject:target]];
    for (NSWindow *window in self.windows)
        if (window != border)
            [window orderOut:nil];
    self.windows = [NSMutableArray arrayWithObject:border];
    self.displays = nil;
    self.selected = nil;
    target.image = nil;
    self.scrolling = [TCScrolling new];
    __weak TCSelector *weakSelf = self;
    self.scrolling.completed = ^(NSImage *image, NSError *error) {
        TCSelector *selector = weakSelf;
        if (!selector)
            return;
        [selector close];
        selector.completed(image, selector.area, error);
    };
    [self.scrolling start:target area:self.area border:border tools:tools];
}

// Exit without touching the clipboard.
- (void)cancel {
    NSError *error = self.editor && !self.editor.image ?
        TCError(UI(MAC_RENDER_FAILED)) : nil;
    [self close];
    self.completed(nil, NSZeroRect, error);
}

// Commit any active text before publishing the screenshot.
- (void)confirm:(BOOL)button {
    if ([self.editor finishText] && !button)
        return;
    [self.editor finishStroke];
    if (!self.editor)
        return;
    NSImage *image = self.editor.image;
    if (!image) {
        [self cancel];
        return;
    }
    [self close];
    self.completed(image, self.area, nil);
}

// Start video directly or attach the screenshot editor to a frozen region.
- (void)selectArea:(NSRect)area region:(BOOL)region {
    self.dragging = NO;
    if (self.recording) {
        if (TCRecordingSize(self.displays, area).width == 0) {
            self.area = NSZeroRect;
            self.tooSmall = YES;
            [self redraw];
            return;
        }
        [self close];
        self.selected(area, region);
        return;
    }
    self.area = area;
    self.editor = [[TCEditor alloc] initWithArea:area displays:self.displays];
    self.editor.overlays = self.windows;
    if (!self.editor.image) {
        [self cancel];
        return;
    }
    __weak TCSelector *weakSelf = self;
    self.editor.changed = ^{ [weakSelf redraw]; };
    self.editor.brushChanged = ^(CGFloat size) { [weakSelf updateBrushCursor:size]; };
    self.editor.action = ^(TCTool tool) {
        if (tool == TCCopy)
            [weakSelf confirm:YES];
        else if (tool == TCScroll)
            [weakSelf beginScrolling];
        else if (tool == TCCancel)
            [weakSelf cancel];
    };
    [self.editor showTools];
    [self redraw];
}

// Keep input-method composition and text undo in the native field editor.
- (BOOL)handleKey:(NSEvent *)event {
    if (self.scrolling)
        return [self.scrolling handleKey:event];
    if (self.resizeEdge) {
        if (event.type == NSEventTypeKeyDown && event.keyCode == 53 && !event.isARepeat) {
            self.dragging = NO;
            self.resizeEdge = 0;
            self.area = self.editor.area;
            [self.editor resizeTo:self.area];
            [self redraw];
        }
        return event.type == NSEventTypeKeyDown;
    }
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
            if (self.editor || (self.dragging && !self.recording)) {
                self.dragging = NO;
                if ([self.editor escape])
                    return YES;
                [self.editor close];
                self.editor = nil;
                self.area = NSZeroRect;
                [self redraw];
            } else {
                [self cancel];
            }
        }
        return YES;
    }
    if (event.keyCode == 36 || event.keyCode == 76) {
        if (input) {
            [(NSTextView *)input insertNewlineIgnoringFieldEditor:nil];
            return YES;
        }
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
        window.acceptsMouseMovedEvents = !recording;
        TCCanvas *view = [[TCCanvas alloc] initWithFrame:window.contentView.bounds];
        view.selector = self;
        view.display = display;
        window.contentView = view;
        [view prepareHint];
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
