#import "Controls.h"
#import "Toolbar.h"
#import <QuartzCore/QuartzCore.h>

@interface TCControls ()
@property(strong) NSPanel *toolbar, *timerBar, *toast;
@property(strong) NSTextField *elapsed;
@property(strong) NSTimer *timer;
@property(strong) NSMutableArray<NSPanel *> *borders;
@property NSTimeInterval start;
@end

@implementation TCControls

// Forward the same actions used by the status menu and hotkeys.
- (void)press:(id)sender {
    NSEvent *event = NSApp.currentEvent;
    if ([sender tag] == TCDiscardRecording && event.type == NSEventTypeLeftMouseUp && event.clickCount > 1)
        return;
    self.action([sender tag]);
}

// Refresh hover and accessibility labels without moving the toolbar.
- (void)refreshLanguage {
    NSStackView *row = (NSStackView *)self.toolbar.contentView;
    for (NSView *view in row.arrangedSubviews) {
        if ([view isKindOfClass:NSButton.class])
            [view setAccessibilityLabel:view.tag == TCShot ? TCLabel(@"截图", @"Screenshot") : TCLabel(@"录屏", @"Record")];
        else
            [view setAccessibilityHelp:TCLabel(@"移动工具栏", @"Move toolbar")];
    }
    [row.menu itemAtIndex:0].title = TCLabel(@"隐藏浮窗", @"Hide toolbar");
    [row.menu itemAtIndex:1].title = TCLabel(@"恢复默认位置", @"Restore default position");
}

// Reuse the initial position and save it only when requested from the menu.
- (void)resetToolbarPosition:(id)sender {
    NSRect work = NSScreen.mainScreen.visibleFrame;
    [self.toolbar setFrameOrigin:NSMakePoint(NSMaxX(work) - 115, NSMidY(work))];
    if (sender)
        [self.toolbar saveFrameUsingName:@"TiCapToolbar"];
}

// Keep the toolbar visible on a valid screen after a display disconnects.
- (void)showToolbar:(BOOL)visible {
    if (!visible) {
        [self.toolbar orderOut:nil];
        return;
    }
    if (!self.toolbar) {
        self.toolbar = TCBar(NSMakeSize(FLOAT_WIDTH, TOOLBAR_HEIGHT), YES);
        NSStackView *row = (NSStackView *)self.toolbar.contentView;
        row.spacing = 3;
        row.edgeInsets = NSEdgeInsetsMake(4, 5, 4, 5);
        NSView *grip = TCGrip(YES);
        [grip setAccessibilityHelp:grip.accessibilityLabel];
        [grip setAccessibilityLabel:@"TiCap"];
        [row addArrangedSubview:grip];
        [row addArrangedSubview:TCButton(@"camera", TCLabel(@"截图", @"Screenshot"), self, @selector(press:), TCShot)];
        [row addArrangedSubview:TCButton(@"record.circle", TCLabel(@"录屏", @"Record"), self, @selector(press:), TCRecord)];
        row.menu = [[NSMenu alloc] initWithTitle:@"TiCap"];
        NSMenuItem *hide = [row.menu addItemWithTitle:TCLabel(@"隐藏浮窗", @"Hide toolbar") action:@selector(press:) keyEquivalent:@""];
        hide.target = self;
        hide.tag = TCToggle;
        NSMenuItem *reset = [row.menu addItemWithTitle:TCLabel(@"恢复默认位置", @"Restore default position")
                                                action:@selector(resetToolbarPosition:) keyEquivalent:@""];
        reset.target = self;
        [self resetToolbarPosition:nil];
        [self.toolbar setFrameAutosaveName:@"TiCapToolbar"];
    }
    [self.toolbar setFrame:[self.toolbar constrainFrameRect:self.toolbar.frame toScreen:self.toolbar.screen ?: NSScreen.mainScreen] display:YES];
    [self.toolbar orderFrontRegardless];
}

// Bring the existing timer to the pointer's screen without restarting it.
- (void)revealRecording {
    [self showTimerOn:TCScreenAt(NSEvent.mouseLocation)];
}

// Center the timer on the recording display or on the display used to recall it.
- (void)showTimerOn:(NSScreen *)screen {
    NSRect work = screen.visibleFrame;
    [self.timerBar setFrameOrigin:NSMakePoint(round(NSMidX(work) - NSWidth(self.timerBar.frame) / 2), NSMaxY(work) - 58)];
    [self.timerBar orderFrontRegardless];
}

// Replace only the buttons while the recording and elapsed time keep running.
- (void)showTimerActions:(NSButton *)sender {
    BOOL confirming = sender.image != nil;
    NSStackView *row = (NSStackView *)self.timerBar.contentView;
    for (NSView *view in row.arrangedSubviews)
        [view removeFromSuperview];
    if (confirming) {
        for (int i = 0; i < 2; ++i) {
            NSString *text = i ? TCLabel(@"确认取消", @"Discard") : TCLabel(@"继续录制", @"Continue");
            NSButton *b = [NSButton buttonWithTitle:text target:self action:i ? @selector(press:) : @selector(showTimerActions:)];
            b.bordered = NO;
            [b setAccessibilityLabel:text];
            b.tag = i ? TCDiscardRecording : 0;
            b.wantsLayer = YES;
            b.layer.cornerRadius = 12;
            b.attributedTitle = [[NSAttributedString alloc] initWithString:text attributes:@{
                NSFontAttributeName:[NSFont systemFontOfSize:13],
                NSForegroundColorAttributeName:TCColor(i ? 0xFF9892 : BAR_TEXT)}];
            if (i)
                b.layer.backgroundColor = TCColor(BAR_DANGER).CGColor;
            [b.widthAnchor constraintEqualToConstant:79].active = YES;
            [b.heightAnchor constraintEqualToConstant:28].active = YES;
            [row addArrangedSubview:b];
        }
        return;
    }
    NSImageView *lamp = TCGrip(NO);
    lamp.image = [NSImage imageWithSystemSymbolName:@"circle.fill" accessibilityDescription:nil];
    lamp.contentTintColor = TCColor(BAR_RED);
    lamp.symbolConfiguration = [NSImageSymbolConfiguration configurationWithPointSize:9 weight:NSFontWeightRegular];
    lamp.wantsLayer = YES;
    CABasicAnimation *pulse = [CABasicAnimation animationWithKeyPath:@"opacity"];
    pulse.fromValue = @1;
    pulse.toValue = @0.65;
    pulse.duration = 0.8;
    pulse.autoreverses = YES;
    pulse.repeatCount = HUGE_VALF;
    [lamp.layer addAnimation:pulse forKey:@"pulse"];
    [row addArrangedSubview:lamp];
    [row addArrangedSubview:self.elapsed];
    NSButton *stop = TCButton(@"stop.fill", TCLabel(@"停止并保存", @"Stop and save"), self, @selector(press:), TCRecord);
    stop.contentTintColor = TCColor(BAR_RED);
    [row addArrangedSubview:stop];
    [row addArrangedSubview:TCButton(@"xmark", TCLabel(@"取消录屏", @"Cancel recording"), self, @selector(showTimerActions:), 0)];
}

// Start a recording-only timer and an optional dashed outline, both excluded from capture.
- (void)showRecording:(NSRect)area border:(BOOL)border {
    self.timerBar = TCBar(NSMakeSize(TIMER_WIDTH, TOOLBAR_HEIGHT), YES);
    NSStackView *row = (NSStackView *)self.timerBar.contentView;
    row.spacing = 8;
    row.layer.cornerRadius = TOOLBAR_HEIGHT / 2;
    self.elapsed = [NSTextField labelWithString:@"00:00:00"];
    self.elapsed.textColor = TCColor(BAR_TEXT);
    self.elapsed.font = [NSFont monospacedDigitSystemFontOfSize:14 weight:NSFontWeightMedium];
    [self.elapsed.widthAnchor constraintEqualToConstant:70].active = YES;
    [self showTimerActions:nil];
    self.timerBar.level = NSStatusWindowLevel + 2;
    [self showTimerOn:TCCaptureScreen(area)];
    self.start = NSProcessInfo.processInfo.systemUptime;
    __weak TCControls *weakSelf = self;
    self.timer = [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer *timer) {
        NSInteger seconds = NSProcessInfo.processInfo.systemUptime - weakSelf.start;
        weakSelf.elapsed.stringValue = [NSString stringWithFormat:@"%02ld:%02ld:%02ld",
            (long)seconds / 3600, (long)seconds / 60 % 60, (long)seconds % 60];
    }];
    [NSRunLoop.mainRunLoop addTimer:self.timer forMode:NSRunLoopCommonModes];
    if (!border)
        return;
    self.borders = [NSMutableArray array];
    NSColor *navy = TCColor(0x17233B), *mint = TCColor(BAR_MINT);
    CAKeyframeAnimation *blink = [CAKeyframeAnimation animationWithKeyPath:@"opacity"];
    blink.calculationMode = kCAAnimationDiscrete;
    blink.values = @[@1, @(BORDER_DIM_PERCENT / 100.0)];
    blink.keyTimes = @[@0, @0.5, @1];
    blink.duration = 2 * BORDER_BLINK_MS / 1000.0;
    blink.repeatCount = HUGE_VALF;
    blink.beginTime = CACurrentMediaTime();
    for (NSScreen *screen in NSScreen.screens) {
        NSRect part = NSIntersectionRect(area, screen.frame);
        if (NSIsEmptyRect(part))
            continue;
        NSPanel *panel = TCBar(part.size, NO);
        panel.contentView = [[NSView alloc] initWithFrame:panel.contentView.bounds];
        panel.contentView.wantsLayer = YES;
        panel.ignoresMouseEvents = YES;
        panel.hasShadow = NO;
        panel.level = NSStatusWindowLevel + 1;
        [panel setFrame:part display:NO];
        panel.contentView.layer.masksToBounds = YES;
        CGFloat scale = screen.backingScaleFactor, width = 2 / scale, length = 8 / scale;
        NSRect rect = NSOffsetRect(NSInsetRect(area, width / 2, width / 2), -part.origin.x, -part.origin.y);
        NSBezierPath *outline = [NSBezierPath bezierPathWithRect:rect];
        for (NSColor *color in @[navy, mint]) {
            CAShapeLayer *line = [CAShapeLayer layer];
            line.frame = panel.contentView.bounds;
            line.contentsScale = scale;
            line.path = outline.CGPath;
            line.strokeColor = color.CGColor;
            line.fillColor = nil;
            line.lineWidth = width;
            if (color == mint)
                line.lineDashPattern = @[@(length), @(length)];
            [panel.contentView.layer addSublayer:line];
        }
        panel.contentView.layer.allowsGroupOpacity = YES;
        [panel.contentView.layer addAnimation:blink forKey:@"blink"];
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
- (void)notice:(NSString *)text area:(NSRect)area {
    [self.toast orderOut:nil];
    NSTextField *label = [NSTextField labelWithString:text];
    label.textColor = TCColor(BAR_TEXT);
    NSPanel *toast = TCBar(NSMakeSize(label.intrinsicContentSize.width + 24, 36), NO);
    [(NSStackView *)toast.contentView addArrangedSubview:label];
    toast.ignoresMouseEvents = YES;
    NSRect work = TCCaptureScreen(area).visibleFrame;
    [toast setFrameOrigin:NSMakePoint(NSMidX(work) - toast.frame.size.width / 2, NSMaxY(work) - 66)];
    [toast orderFrontRegardless];
    self.toast = toast;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 1500 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
        [toast orderOut:nil];
    });
}

// Publish images or file URLs directly to the general pasteboard.
- (BOOL)copyObject:(id<NSPasteboardWriting>)object {
    NSPasteboard *board = NSPasteboard.generalPasteboard;
    [board clearContents];
    return [board writeObjects:@[object]];
}

// Confirm a completed screenshot after the selection windows have closed.
- (void)publishScreenshot:(NSImage *)image area:(NSRect)area {
    BOOL copied = [self copyObject:image];
    [self notice:copied ? TCLabel(@"截图已复制到剪贴板", @"Screenshot copied to clipboard")
                        : TCLabel(@"无法复制截图", @"Could not copy screenshot") area:area];
}

// Report saved files and recordings canceled by a display change.
- (void)publishMovie:(NSURL *)file area:(NSRect)area copy:(BOOL)copy displayChanged:(BOOL)displayChanged {
    if (file) {
        if (copy && ![self copyObject:file]) {
            NSAlert *alert = [NSAlert new];
            alert.messageText = displayChanged
                ? TCLabel(@"显示器变化，录屏已保存但复制失败", @"Display changed. Recording saved. Copy failed.")
                : TCLabel(@"录屏已保存，但复制失败", @"Recording saved. Copy failed.");
            alert.informativeText = file.path;
            [NSApp activate];
            [alert runModal];
        } else if (displayChanged) {
            [self notice:TCLabel(@"显示器布局已更改，录屏已停止并保存", @"Display layout changed. Recording stopped and saved.") area:area];
        } else {
            [self notice:copy ? TCLabel(@"录屏已保存并复制到剪贴板", @"Recording saved and copied to clipboard")
                                : TCLabel(@"录屏已保存到本地", @"Recording saved locally") area:area];
        }
    } else if (displayChanged)
        [self notice:TCLabel(@"显示器布局已更改，录屏已取消", @"Display layout changed. Recording canceled.") area:area];
    else
        [self notice:TCLabel(@"已取消录屏", @"Recording canceled") area:area];
}
@end
