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
NSView *TCGrip(void) {
    TCHandle *grip = [TCHandle new];
    grip.image = [NSImage imageWithSystemSymbolName:@"ellipsis" accessibilityDescription:nil];
    grip.contentTintColor = NSColor.lightGrayColor;
    [grip setAccessibilityLabel:TCLabel(@"移动工具栏", @"Move toolbar")];
    [grip.widthAnchor constraintEqualToConstant:16].active = YES;
    [grip.heightAnchor constraintEqualToConstant:28].active = YES;
    return grip;
}

// Use the same label for the hover tip and VoiceOver.
NSButton *TCButton(NSString *symbol, NSString *hint, id target, SEL action, NSInteger tag) {
    NSImage *icon = [NSImage imageWithSystemSymbolName:symbol accessibilityDescription:hint];
    NSButton *button = [NSButton buttonWithImage:icon target:target action:action];
    button.bordered = NO;
    button.tag = tag;
    button.contentTintColor = NSColor.whiteColor;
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
    label.textColor = NSColor.whiteColor;
    NSSize size = NSMakeSize(ceil(label.intrinsicContentSize.width) + 16, ceil(label.intrinsicContentSize.height) + 10);
    self.tip = TCBar(size);
    self.tip.ignoresMouseEvents = YES;
    self.tip.level = self.level + 1;
    [(NSStackView *)self.tip.contentView addArrangedSubview:label];
    [self.tip setFrameOrigin:TCTipOrigin(work, self.frame, other, button, size)];
    [self.tip orderFrontRegardless];
}

// Cancel pending and visible tips together when a control loses hover.
- (void)hideTip {
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(showTip) object:nil];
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
TCBarPanel *TCBar(NSSize size) {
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
    row.layer.backgroundColor = [NSColor colorWithRed:0.19 green:0.25 blue:0.34 alpha:0.98].CGColor;
    row.layer.borderWidth = 1;
    row.layer.borderColor = [NSColor colorWithWhite:1 alpha:0.32].CGColor;
    row.layer.cornerRadius = 12;
    panel.contentView = row;
    [row addTrackingArea:[[NSTrackingArea alloc] initWithRect:NSZeroRect
        options:NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved | NSTrackingActiveAlways | NSTrackingInVisibleRect
        owner:panel userInfo:nil]];
    return panel;
}
