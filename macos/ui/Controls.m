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
- (void)press:(id)sender { self.action([sender tag]); }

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
}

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
        [grip setAccessibilityLabel:@"TiCap"];
        [row addArrangedSubview:grip];
        [row addArrangedSubview:TCButton(@"camera", TCLabel(@"截图", @"Screenshot"), self, @selector(press:), TCShot)];
        [row addArrangedSubview:TCButton(@"record.circle", TCLabel(@"录屏", @"Record"), self, @selector(press:), TCRecord)];
        for (NSButton *b in row.arrangedSubviews)
            if ([b isKindOfClass:NSButton.class])
                b.contentTintColor = NSColor.systemMintColor;
        row.menu = [[NSMenu alloc] initWithTitle:@"TiCap"];
        NSMenuItem *hide = [row.menu addItemWithTitle:TCLabel(@"隐藏浮窗", @"Hide toolbar") action:@selector(press:) keyEquivalent:@""];
        hide.target = self;
        hide.tag = TCToggle;
        NSRect work = NSScreen.mainScreen.visibleFrame;
        [self.toolbar setFrameOrigin:NSMakePoint(NSMaxX(work) - 115, NSMidY(work))];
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

// Start a recording-only timer and an optional dashed outline, both excluded from capture.
- (void)showRecording:(NSRect)area border:(BOOL)border {
    self.timerBar = TCBar(NSMakeSize(143, 38));
    NSStackView *row = (NSStackView *)self.timerBar.contentView;
    [row addArrangedSubview:TCGrip()];
    self.elapsed = [NSTextField labelWithString:@"00:00:00"];
    self.elapsed.textColor = NSColor.whiteColor;
    self.elapsed.font = [NSFont monospacedDigitSystemFontOfSize:13 weight:NSFontWeightMedium];
    [self.elapsed.widthAnchor constraintEqualToConstant:70].active = YES;
    [row addArrangedSubview:self.elapsed];
    NSButton *stop = TCButton(@"stop.circle.fill", TCLabel(@"停止并保存", @"Stop and save"), self, @selector(press:), TCRecord);
    stop.contentTintColor = NSColor.systemRedColor;
    [row addArrangedSubview:stop];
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
- (void)notice:(NSString *)text area:(NSRect)area {
    [self.toast orderOut:nil];
    NSTextField *label = [NSTextField labelWithString:text];
    label.textColor = NSColor.whiteColor;
    NSPanel *toast = TCBar(NSMakeSize(label.intrinsicContentSize.width + 24, 36));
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
}
@end
