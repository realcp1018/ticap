#import "TiCap.h"

@interface TCApp : NSObject <NSApplicationDelegate, NSMenuDelegate>
@property(strong) NSStatusItem *item;
@property(strong) TCControls *controls;
@property(strong) TCPreferences *preferences;
@property(strong) TCSelector *selector;
@property(strong) TCRecorder *recorder;
@property(strong) NSRunningApplication *previousApp;
@property BOOL toolbarVisible, stopping, quitting;
@end

@implementation TCApp

// Switch the menu bar icon while a recording is starting or running.
- (void)updateIcon {
    NSImage *icon = [NSImage imageWithSystemSymbolName:self.recorder ? @"stop.circle.fill" : @"camera.viewfinder"
        accessibilityDescription:@"TiCap"];
    icon.template = YES;
    self.item.button.image = icon;
    self.item.button.toolTip = self.recorder ? TCLabel(@"TiCap 正在录屏", @"TiCap is recording") : TCAppTip;
}

// Set up a menu bar app without a Dock icon or a background polling loop.
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    self.controls = [TCControls new];
    self.preferences = [TCPreferences new];
    __weak TCApp *weakSelf = self;
    self.controls.action = self.preferences.action = ^(TCAction action) { [weakSelf perform:action]; };
    [self.preferences registerShortcuts];
    self.item = [NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
    self.item.menu = [[NSMenu alloc] initWithTitle:@"TiCap"];
    self.item.menu.autoenablesItems = NO;
    self.item.menu.delegate = self;
    [self updateIcon];
    self.toolbarVisible = ![NSUserDefaults.standardUserDefaults boolForKey:@"HideToolbar"];
    [self.controls showToolbar:self.toolbarVisible];
    [self menuNeedsUpdate:self.item.menu];
}

// Build labels at menu-open time so shortcut edits and recording state are current.
- (void)menuNeedsUpdate:(NSMenu *)menu {
    [menu removeAllItems];
    NSMenuItem *version = [menu addItemWithTitle:[@"TiCap " stringByAppendingString:TCVersion()] action:nil keyEquivalent:@""];
    version.enabled = NO;
    [menu addItem:NSMenuItem.separatorItem];
    NSArray *labels = @[TCLabel(@"截图", @"Screenshot"),
        self.recorder ? TCLabel(@"停止并保存", @"Stop and save") : TCLabel(@"录屏", @"Record"),
        self.toolbarVisible ? TCLabel(@"隐藏浮窗", @"Hide toolbar") : TCLabel(@"显示浮窗", @"Show toolbar"),
        TCLabel(@"设置…", @"Settings…"), TCLabel(@"退出 TiCap", @"Quit TiCap")];
    for (NSInteger i = TCShot; i <= TCQuit; ++i) {
        if (i == TCSettings || i == TCQuit)
            [menu addItem:NSMenuItem.separatorItem];
        NSString *title = labels[i - 1];
        if (i <= TCToggle)
            title = [NSString stringWithFormat:@"%@    %@", title, [self.preferences shortcut:i]];
        NSMenuItem *item = [menu addItemWithTitle:title action:@selector(menuAction:) keyEquivalent:@""];
        item.tag = i;
        item.target = self;
        item.enabled = i == TCQuit || (!self.selector && !self.stopping && (!self.recorder || i == TCRecord));
    }
}

// Let the menu leave the screen before requesting the frozen desktop.
- (void)menuAction:(NSMenuItem *)item {
    dispatch_async(dispatch_get_main_queue(), ^{ [self perform:item.tag]; });
}

// Guide the user to Screen Recording permissions only when capture is requested.
- (BOOL)canCapture {
    if (CGPreflightScreenCaptureAccess() || CGRequestScreenCaptureAccess())
        return YES;
    [NSApp activate];
    NSAlert *alert = [NSAlert new];
    alert.messageText = TCLabel(@"请允许 TiCap 录制屏幕", @"Allow TiCap to record the screen");
    alert.informativeText = TCLabel(@"在系统设置的“隐私与安全性”中允许屏幕录制，然后重新打开 TiCap。",
        @"Allow screen recording under Privacy & Security in System Settings, then reopen TiCap.");
    [alert addButtonWithTitle:TCLabel(@"打开系统设置", @"Open System Settings")];
    [alert addButtonWithTitle:TCLabel(@"取消", @"Cancel")];
    if (alert.runModal == NSAlertFirstButtonReturn)
        [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:
            @"x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture"]];
    return NO;
}

// Publish images or file URLs directly to the general pasteboard.
- (BOOL)copyObject:(id<NSPasteboardWriting>)object {
    NSPasteboard *board = NSPasteboard.generalPasteboard;
    [board clearContents];
    return [board writeObjects:@[object]];
}

// Return keyboard focus to the app where the user started capturing.
- (void)endSelection {
    self.selector = nil;
    NSRunningApplication *previous = self.previousApp;
    self.previousApp = nil;
    if (NSApp.isActive && previous && !previous.terminated && !previous.active) {
        [NSApp yieldActivationToApplication:previous];
        [previous activateWithOptions:0];
    }
}

// Restore the user's toolbar preference only after all capture windows have gone.
- (void)restore {
    [self updateIcon];
    if (!self.quitting)
        [self.controls showToolbar:self.toolbarVisible];
}

// Deliver the completed movie even if a display was disconnected mid-recording.
- (void)movieReady:(NSURL *)file error:(NSError *)error {
    [self.controls hideRecording];
    self.recorder = nil;
    self.stopping = NO;
    [self restore];
    if (file) {
        BOOL copied = TCCopyMovies() && [self copyObject:file];
        [self.controls notice:copied ? TCLabel(@"录屏已复制到剪贴板", @"Recording copied to clipboard")
                                     : TCLabel(@"录屏已保存", @"Recording saved")];
    }
    if (self.quitting)
        [NSApp replyToApplicationShouldTerminate:YES];
    else if (error)
        [NSApp presentError:error];
}

// Release the frozen screenshots before starting the live display streams.
- (void)record:(NSArray<TCDisplay *> *)displays area:(NSRect)area region:(BOOL)region {
    [self endSelection];
    for (TCDisplay *display in displays)
        display.image = nil;
    self.recorder = [TCRecorder new];
    [self updateIcon];
    __weak TCApp *weakSelf = self;
    self.recorder.started = ^{
        if (!weakSelf.stopping)
            [weakSelf.controls showRecording:area border:region];
    };
    self.recorder.finished = ^(NSURL *file, NSError *error) { [weakSelf movieReady:file error:error]; };
    [self.recorder start:displays area:area folder:TCMovieFolder()];
}

// Ignore stale asynchronous snapshots after cancellation or a display reconfiguration.
- (void)select:(BOOL)recording {
    if (![self canCapture])
        return;
    self.previousApp = NSWorkspace.sharedWorkspace.frontmostApplication;
    [self.preferences hide];
    [self.controls showToolbar:NO];
    self.selector = [TCSelector new];
    __weak TCApp *weakSelf = self;
    __weak TCSelector *session = self.selector;
    self.selector.completed = ^(NSImage *image) {
        [weakSelf endSelection];
        [weakSelf restore];
        if (image) {
            BOOL copied = [weakSelf copyObject:image];
            [weakSelf.controls notice:copied ? TCLabel(@"截图已复制到剪贴板", @"Screenshot copied to clipboard")
                                            : TCLabel(@"无法复制截图", @"Could not copy screenshot")];
        }
    };
    [TCDisplay freeze:^(NSArray<TCDisplay *> *displays, NSError *error) {
        TCSelector *selector = session;
        if (!selector || selector != weakSelf.selector)
            return;
        if (!displays) {
            [selector cancel];
            [NSApp presentError:error ?: TCError(TCLabel(@"截图失败。", @"Screen capture failed."))];
            return;
        }
        selector.selected = ^(NSRect area, BOOL region) { [weakSelf record:displays area:area region:region]; };
        [selector show:displays recording:recording];
    }];
}

// Coalesce repeated stop requests until the writer has finished.
- (void)stopRecording {
    if (self.recorder && !self.stopping) {
        self.stopping = YES;
        [self.controls hideRecording];
        [self.recorder stop];
    }
}

// Route the toolbar, status item and registered shortcuts through one action path.
- (void)perform:(TCAction)action {
    if (action == TCQuit) {
        [NSApp terminate:nil];
    } else if (self.recorder) {
        if (action == TCRecord)
            [self stopRecording];
    } else if (!self.selector && !NSApp.modalWindow) {
        if (action == TCShot || action == TCRecord)
            [self select:action == TCRecord];
        else if (action == TCSettings)
            [self.preferences show];
        else if (action == TCToggle) {
            self.toolbarVisible = !self.toolbarVisible;
            [NSUserDefaults.standardUserDefaults setBool:!self.toolbarVisible forKey:@"HideToolbar"];
            [self.controls showToolbar:self.toolbarVisible];
        }
    }
}

// Invalidate the old screen geometry and finalize any recording safely.
- (void)applicationDidChangeScreenParameters:(NSNotification *)notification {
    [self.selector cancel];
    [self stopRecording];
    if (!self.recorder)
        [self restore];
}

// Never leave an inactive fullscreen overlay blocking the desktop.
- (void)applicationDidResignActive:(NSNotification *)notification {
    [self.selector cancel];
}

// Wait for the MP4 container to close before exiting.
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender {
    self.quitting = YES;
    [self.selector cancel];
    if (!self.recorder)
        return NSTerminateNow;
    [self stopRecording];
    return NSTerminateLater;
}
@end

// Keep the delegate alive for the entire menu bar application session.
int main(void) {
    @autoreleasepool {
        NSApplication *app = NSApplication.sharedApplication;
        __attribute__((objc_precise_lifetime)) TCApp *delegate = [TCApp new];
        app.delegate = delegate;
        [app run];
        app.delegate = nil;
    }
    return 0;
}
