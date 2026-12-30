#import "Toolbar.h"
#import "TiCap.h"
#import "capture/Desktop.h"
#import <QuartzCore/QuartzCore.h>
#include "../../common/tooltip.h"

// Find the display containing the pointer for selection and panel placement.
NSScreen *TCScreenAt(NSPoint point) {
    for (NSScreen *screen in NSScreen.screens)
        if (NSPointInRect(point, screen.frame))
            return screen;
    return NSScreen.mainScreen;
}

// Prefer the display covering most of the selection. Full desktops follow the pointer.
NSScreen *TCCaptureScreen(NSRect area) {
    NSScreen *screen = TCScreenAt(NSEvent.mouseLocation);
    if (NSEqualRects(area, TCDesktopBounds()))
        return screen;
    NSRect part = NSIntersectionRect(area, screen.frame);
    CGFloat best = NSWidth(part) * NSHeight(part);
    for (NSScreen *candidate in NSScreen.screens) {
        part = NSIntersectionRect(area, candidate.frame);
        CGFloat size = NSWidth(part) * NSHeight(part);
        if (size > best) {
            best = size;
            screen = candidate;
        }
    }
    return screen;
}

@interface TCHandle : NSImageView
@end

@implementation TCHandle
// Accept a drag while another application is active.
- (BOOL)acceptsFirstMouse:(NSEvent *)event { return YES; }

// Let the grip move its panel without taking focus from the current application.
- (void)mouseDown:(NSEvent *)event { [self.window performWindowDragWithEvent:event]; }
@end

// Share the same drag handle between the floating bar and screenshot tools.
NSImageView *TCGrip(BOOL cat) {
    TCHandle *grip = [TCHandle new];
    grip.image = [NSImage imageWithSize:NSMakeSize(18, 18) flipped:YES drawingHandler:^BOOL(NSRect rect) {
        if (!cat) {
            [TCColor(0xA0AEC2) setFill];
            for (int y = 2; y <= 14; y += 6)
                for (int x = 5; x <= 11; x += 6)
                    [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(x, y, 2.5, 2.5)] fill];
            return YES;
        }
        [TCColor(BAR_MINT) setFill];
        NSPoint ears[] = {{0, 8}, {2, 1}, {3, 1}, {6, 4}, {12, 4}, {15, 1}, {16, 1}, {18, 8}};
        NSBezierPath *head = [NSBezierPath bezierPathWithRoundedRect:NSMakeRect(0, 4, 18, 13) xRadius:5 yRadius:5];
        [head fill];
        NSBezierPath *tips = [NSBezierPath bezierPath];
        [tips appendBezierPathWithPoints:ears count:8];
        [tips fill];
        [TCColor(BAR_NAVY) set];
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(2, 7, 6, 6)] fill];
        NSBezierPath *wink = [NSBezierPath bezierPath];
        [wink appendBezierPathWithArcWithCenter:NSMakePoint(13, 10) radius:2 startAngle:180 endAngle:360];
        wink.lineWidth = 1.7;
        wink.lineCapStyle = NSLineCapStyleRound;
        [wink stroke];
        [TCColor(BAR_RED) setFill];
        [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(3, 8, 4, 4)] fill];
        return YES;
    }];
    [grip setAccessibilityLabel:TCLabel(@"移动工具栏", @"Move toolbar")];
    [grip.widthAnchor constraintEqualToConstant:cat ? 28 : 16].active = YES;
    [grip.heightAnchor constraintEqualToConstant:28].active = YES;
    return grip;
}

// Use the same label for the hover tip and VoiceOver.
NSButton *TCButton(NSString *symbol, NSString *hint, id target, SEL action, NSInteger tag) {
    NSImage *icon = [NSImage imageWithSystemSymbolName:symbol accessibilityDescription:hint];
    NSButton *button = [NSButton buttonWithImage:icon target:target action:action];
    button.bordered = NO;
    button.tag = tag;
    button.wantsLayer = YES;
    button.layer.cornerRadius = 9;
    button.contentTintColor = TCColor([symbol isEqualToString:@"xmark"] ? BAR_MUTED : BAR_TEXT);
    button.symbolConfiguration = [NSImageSymbolConfiguration configurationWithPointSize:16 weight:NSFontWeightMedium];
    [button setAccessibilityLabel:hint];
    [button.widthAnchor constraintEqualToConstant:28].active = YES;
    [button.heightAnchor constraintEqualToConstant:28].active = YES;
    return button;
}

// Anchor to the hovered button while keeping both toolbar rows clear.
NSPoint TCTipOrigin(NSRect work, NSRect bar, NSRect other, NSRect button, NSSize size) {
    if (!NSIsEmptyRect(other))
        bar = NSUnionRect(bar, other);
    CGFloat x = NSMidX(button) - size.width / 2;
    ToolbarPoint p = tooltipOrigin(TCToolbarRect(work), TCToolbarRect(bar), x, size.width, size.height, TOOLBAR_GAP);
    return NSMakePoint(round(p.x), round(-p.y - size.height));
}

@interface TCBarPanel ()
@property(weak) NSView *hovered;
@property BOOL closeHighlighted;
@property(strong) NSPanel *tip;
@end

@implementation TCBarPanel

// Prefer the space above both rows, then try the sides before going below.
- (void)showTip {
    NSView *view = self.hovered;
    if (!self.visible || !view)
        return;
    NSRect button = [self convertRectToScreen:[view convertRect:view.bounds toView:nil]];
    if (!NSPointInRect(NSEvent.mouseLocation, button))
        return;
    NSRect work = TCScreenAt(NSEvent.mouseLocation).visibleFrame;
    NSRect other = self.otherRow.visible ? self.otherRow.frame : NSZeroRect;
    NSTextField *label = [NSTextField labelWithString:view.accessibilityLabel];
    label.font = [NSFont toolTipsFontOfSize:0];
    label.textColor = TCColor(BAR_TEXT);
    NSSize size = NSMakeSize(ceil(label.intrinsicContentSize.width) + 16, ceil(label.intrinsicContentSize.height) + 10);
    self.tip = TCBar(size, NO);
    self.tip.ignoresMouseEvents = YES;
    self.tip.level = self.level + 1;
    [(NSStackView *)self.tip.contentView addArrangedSubview:label];
    [self.tip setFrameOrigin:TCTipOrigin(work, self.frame, other, button, size)];
    [self.tip orderFrontRegardless];
}

// Cancel pending and visible tips together when a control loses hover.
- (void)hideTip {
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(showTip) object:nil];
    if ([self.hovered isKindOfClass:NSButton.class]) {
        NSButton *b = (NSButton *)self.hovered;
        if (b.layer.backgroundColor && CGColorEqualToColor(b.layer.backgroundColor, TCColor(BAR_HOVER).CGColor))
            b.layer.backgroundColor = NULL;
        if (self.closeHighlighted)
            b.contentTintColor = TCColor(BAR_MUTED);
    }
    self.closeHighlighted = NO;
    self.hovered = nil;
    [self.tip orderOut:nil];
    self.tip = nil;
}

// Start the delay only when the pointer reaches a different control.
- (void)mouseMoved:(NSEvent *)event {
    NSView *view = [self.contentView hitTest:event.locationInWindow];
    if (![view isKindOfClass:NSButton.class] && ![view isKindOfClass:TCHandle.class])
        view = nil;
    if (view == self.hovered)
        return;
    [self hideTip];
    self.hovered = view;
    if ([view isKindOfClass:NSButton.class] && [(NSButton *)view isEnabled] && !view.layer.backgroundColor) {
        NSButton *b = (NSButton *)view;
        b.layer.backgroundColor = TCColor(BAR_HOVER).CGColor;
        self.closeHighlighted = [b.contentTintColor isEqual:TCColor(BAR_MUTED)];
        if (self.closeHighlighted)
            b.contentTintColor = TCColor(BAR_RED);
    }
    if (view)
        [self performSelector:@selector(showTip) withObject:nil afterDelay:0.35];
}

// Handle a pointer that stops as soon as it enters the panel.
- (void)mouseEntered:(NSEvent *)event { [self mouseMoved:event]; }

// Clear the tip when the pointer leaves either toolbar row.
- (void)mouseExited:(NSEvent *)event { [self hideTip]; }

// Remove the tip before a button action or a handle drag starts.
- (void)sendEvent:(NSEvent *)event {
    if (event.type == NSEventTypeLeftMouseDown || event.type == NSEventTypeRightMouseDown)
        [self hideTip];
    if (self.contentView.menu && (event.type == NSEventTypeRightMouseDown ||
        (event.type == NSEventTypeLeftMouseDown && (event.modifierFlags & NSEventModifierFlagControl)))) {
        [NSMenu popUpContextMenu:self.contentView.menu withEvent:event forView:self.contentView];
        return;
    }
    [super sendEvent:event];
}

// Cover keyboard dismissal and replacement of the options row.
- (void)orderOut:(id)sender {
    [self hideTip];
    [super orderOut:sender];
}
@end

// Use a nonactivating panel so toolbar clicks leave the capture overlay in focus.
TCBarPanel *TCBar(NSSize size, BOOL controls) {
    TCBarPanel *panel = [[TCBarPanel alloc] initWithContentRect:NSMakeRect(0, 0, size.width, size.height)
        styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
        backing:NSBackingStoreBuffered defer:NO];
    panel.opaque = NO;
    panel.backgroundColor = NSColor.clearColor;
    panel.hasShadow = YES;
    panel.hidesOnDeactivate = NO;
    panel.releasedWhenClosed = NO;
    panel.level = NSFloatingWindowLevel;
    panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
    panel.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    NSStackView *row = [[NSStackView alloc] initWithFrame:panel.contentView.bounds];
    row.orientation = NSUserInterfaceLayoutOrientationHorizontal;
    row.alignment = NSLayoutAttributeCenterY;
    row.edgeInsets = NSEdgeInsetsMake(4, 7, 4, 7);
    row.spacing = 4;
    row.wantsLayer = YES;
    row.layer.backgroundColor = TCColor(BAR_NAVY).CGColor;
    row.layer.borderWidth = 1;
    row.layer.borderColor = (controls ? TCColor(BAR_MINT) : [TCColor(BAR_TEXT) colorWithAlphaComponent:0.14]).CGColor;
    row.layer.cornerRadius = MIN(TOOLBAR_RADIUS, size.height / 2);
    panel.contentView = row;
    [row addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect
        options:NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved | NSTrackingActiveAlways | NSTrackingInVisibleRect
        owner:panel userInfo:nil]];
    return panel;
}
