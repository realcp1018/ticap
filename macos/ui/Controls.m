#import "TiCap.h"
#import <QuartzCore/QuartzCore.h>
#include "../../common/tooltip.h"

NSString *const TCAppTip = @"TiCap";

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

@interface TCControls ()
@property(strong) NSPanel *toolbar, *timerBar, *toast;
@property(strong) NSTextField *elapsed;
@property(strong) NSTimer *timer;
@property(strong) NSMutableArray<NSPanel *> *borders;
@property NSTimeInterval start;
@end

@implementation TCControls

// Forward the same actions used by the status menu and hotkeys.
- (void)press:(NSButton *)button { self.action(button.tag); }

// Keep the toolbar visible on a valid screen after a display disconnects.
- (void)showToolbar:(BOOL)visible {
    if (!visible) {
        [self.toolbar orderOut:nil];
        return;
    }
    if (!self.toolbar) {
        self.toolbar = TCBar(NSMakeSize(94, TOOLBAR_HEIGHT));
        NSStackView *row = (NSStackView *)self.toolbar.contentView;
        NSView *grip = TCGrip();
        [grip setAccessibilityHelp:grip.accessibilityLabel];
        [grip setAccessibilityLabel:TCAppTip];
        [row addArrangedSubview:grip];
        [row addArrangedSubview:TCButton(@"camera", TCLabel(@"截图", @"Screenshot"), self, @selector(press:), TCShot)];
        [row addArrangedSubview:TCButton(@"record.circle", TCLabel(@"录屏", @"Record"), self, @selector(press:), TCRecord)];
        for (NSButton *b in row.arrangedSubviews)
            if ([b isKindOfClass:NSButton.class])
                b.contentTintColor = NSColor.systemMintColor;
        NSRect work = NSScreen.mainScreen.visibleFrame;
        [self.toolbar setFrameOrigin:NSMakePoint(NSMaxX(work) - 115, NSMidY(work))];
        [self.toolbar setFrameAutosaveName:@"TiCapToolbar"];
    }
    [self.toolbar setFrame:[self.toolbar constrainFrameRect:self.toolbar.frame toScreen:self.toolbar.screen ?: NSScreen.mainScreen] display:YES];
    [self.toolbar orderFrontRegardless];
}

// Start a recording-only timer and an optional dashed outline, both excluded from capture.
- (void)showRecording:(NSRect)area border:(BOOL)border {
    self.timerBar = TCBar(NSMakeSize(143, 38));
    NSStackView *row = (NSStackView *)self.timerBar.contentView;
    [row addArrangedSubview:TCGrip()];
    self.elapsed = [NSTextField labelWithString:@"00:00"];
    self.elapsed.textColor = NSColor.whiteColor;
    self.elapsed.font = [NSFont monospacedDigitSystemFontOfSize:13 weight:NSFontWeightMedium];
    [self.elapsed.widthAnchor constraintEqualToConstant:70].active = YES;
    [row addArrangedSubview:self.elapsed];
    NSButton *stop = TCButton(@"stop.circle.fill", TCLabel(@"停止并保存", @"Stop and save"), self, @selector(press:), TCRecord);
    stop.contentTintColor = NSColor.systemRedColor;
    [row addArrangedSubview:stop];
    NSRect work = TCScreenAt(NSEvent.mouseLocation).visibleFrame;
    [self.timerBar setFrameOrigin:NSMakePoint(NSMaxX(work) - 163, NSMaxY(work) - 58)];
    self.timerBar.level = NSStatusWindowLevel + 2;
    [self.timerBar orderFrontRegardless];
    self.start = NSProcessInfo.processInfo.systemUptime;
    __weak TCControls *weakSelf = self;
    self.timer = [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer *timer) {
        NSInteger seconds = NSProcessInfo.processInfo.systemUptime - weakSelf.start;
        weakSelf.elapsed.stringValue = [NSString stringWithFormat:@"%02ld:%02ld", (long)seconds / 60, (long)seconds % 60];
    }];
    [NSRunLoop.mainRunLoop addTimer:self.timer forMode:NSRunLoopCommonModes];
    if (!border)
        return;
    self.borders = [NSMutableArray array];
    for (NSScreen *screen in NSScreen.screens) {
        NSRect part = NSIntersectionRect(area, screen.frame);
        if (NSIsEmptyRect(part))
            continue;
        NSPanel *panel = TCBar(part.size);
        panel.contentView = [[NSView alloc] initWithFrame:panel.contentView.bounds];
        panel.contentView.wantsLayer = YES;
        panel.ignoresMouseEvents = YES;
        panel.hasShadow = NO;
        panel.level = NSStatusWindowLevel + 1;
        [panel setFrame:part display:NO];
        CAShapeLayer *line = [CAShapeLayer layer];
        line.frame = panel.contentView.bounds;
        panel.contentView.layer.masksToBounds = YES;
        NSRect rect = NSOffsetRect(NSInsetRect(area, 1, 1), -part.origin.x, -part.origin.y);
        line.path = [NSBezierPath bezierPathWithRect:rect].CGPath;
        line.strokeColor = NSColor.systemMintColor.CGColor;
        line.fillColor = nil;
        line.lineWidth = 2;
        line.lineDashPattern = @[@7, @5];
        CABasicAnimation *pulse = [CABasicAnimation animationWithKeyPath:@"opacity"];
        pulse.fromValue = @1;
        pulse.toValue = @0.25;
        pulse.duration = 0.55;
        pulse.autoreverses = YES;
        pulse.repeatCount = HUGE_VALF;
        [line addAnimation:pulse forKey:@"pulse"];
        [panel.contentView.layer addSublayer:line];
        [panel orderFrontRegardless];
        [self.borders addObject:panel];
    }
}

// Stop all repeating work when the recording ends.
- (void)hideRecording {
    [self.timer invalidate];
    self.timer = nil;
    [self.timerBar orderOut:nil];
    self.timerBar = nil;
    for (NSPanel *panel in self.borders)
        [panel orderOut:nil];
    self.borders = nil;
}

// Confirm clipboard delivery without asking for notification permission.
- (void)notice:(NSString *)text {
    [self.toast orderOut:nil];
    NSTextField *label = [NSTextField labelWithString:text];
    label.textColor = NSColor.whiteColor;
    NSPanel *toast = TCBar(NSMakeSize(label.intrinsicContentSize.width + 24, 36));
    [(NSStackView *)toast.contentView addArrangedSubview:label];
    toast.ignoresMouseEvents = YES;
    NSRect work = TCScreenAt(NSEvent.mouseLocation).visibleFrame;
    [toast setFrameOrigin:NSMakePoint(NSMidX(work) - toast.frame.size.width / 2, NSMaxY(work) - 66)];
    [toast orderFrontRegardless];
    self.toast = toast;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 1500 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
        [toast orderOut:nil];
    });
}
@end
