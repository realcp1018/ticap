#import "TiCap.h"
#import "capture/Desktop.h"
#import "capture/Recorder.h"
#import "capture/RecordingFiles.h"
#import "capture/Selector.h"
#import "settings/Hotkeys.h"
#import "settings/Preferences.h"
#import "ui/Controls.h"
#import "ui/StatusMenu.h"

@interface TCApp : NSObject <NSApplicationDelegate, TCStatusMenuTarget>
@property(strong) NSStatusItem *item;
@property(strong) TCControls *controls;
@property(strong) TCHotkeys *hotkeys;
@property(strong) TCPreferences *preferences;
@property(strong) TCSelector *selector;
@property(strong) TCRecorder *recorder;
@property(strong) NSRunningApplication *previousApp;
@property BOOL toolbarVisible, quitting;
@end

@implementation TCApp

// Set up a menu bar app without a Dock icon or a background polling loop.
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    NSString *language = [NSUserDefaults.standardUserDefaults stringForKey:@"Language"]
        ?: NSBundle.mainBundle.preferredLocalizations.firstObject;
    for (int i = 0; i < TC_LANGUAGE_COUNT; ++i)
        if ([language isEqualToString:tcStrings[i][TC_TEXT_LANGUAGE_CODE]]) {
            tcLanguage = i;
            break;
        }
    self.controls = [TCControls new];
    self.hotkeys = [TCHotkeys new];
    self.preferences = [[TCPreferences alloc] initWithHotkeys:self.hotkeys];
    __weak TCApp *weakSelf = self;
    self.controls.action = ^(TCAction action) { [weakSelf perform:action]; };
    self.hotkeys.action = ^(TCAction action) {
        if (!weakSelf.preferences.active)
            [weakSelf perform:action];
    };
    self.item = [NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
    self.item.button.target = self;
    self.item.button.action = @selector(statusClick:);
    [self.item.button sendActionOn:NSEventMaskLeftMouseUp | NSEventMaskRightMouseUp];
    TCUpdateStatusIcon(self.item.button, NO);
    self.toolbarVisible = ![NSUserDefaults.standardUserDefaults boolForKey:@"HideToolbar"];
    [self.controls showToolbar:self.toolbarVisible];
    NSInteger days = TCCleanupDays();
    if (days)
        TCCleanRecordings(TCMovieFolder(), days);
    [self.hotkeys registerShortcuts];
}

// Reveal the active controls without toggling an already visible toolbar off.
- (void)revealControls {
    if (self.recorder)
        [self.controls revealRecording];
    else if (!self.selector && !self.toolbarVisible)
        [self perform:TCToggle];
    else if (!self.selector)
        [self.controls showToolbar:YES];
}

// A second launch should bring back a hidden toolbar.
- (BOOL)applicationShouldHandleReopen:(NSApplication *)sender hasVisibleWindows:(BOOL)visible {
    [self revealControls];
    return NO;
}

// Apply the app-specific language immediately, including already created controls.
- (void)changeLanguage:(NSMenuItem *)item {
    if (item.state == NSControlStateValueOn)
        return;
    tcLanguage = (int)item.tag;
    [NSUserDefaults.standardUserDefaults setObject:UI(LANGUAGE_CODE) forKey:@"Language"];
    [self.controls refreshLanguage];
    [self.preferences refreshLanguage];
    TCUpdateStatusIcon(self.item.button, self.recorder != nil);
}

// Reveal hidden controls on a normal click or open the menu for the current state.
- (void)statusClick:(NSStatusBarButton *)button {
    NSEvent *event = NSApp.currentEvent;
    if (event.type == NSEventTypeLeftMouseUp && !(event.modifierFlags & NSEventModifierFlagControl) &&
        (self.recorder || !self.toolbarVisible)) {
        [self revealControls];
        return;
    }
    NSMenu *menu = TCStatusMenu(self, self.hotkeys, self.toolbarVisible, self.recorder != nil,
                                self.selector || self.recorder.stopping);
    NSPoint origin = NSMakePoint(0, button.isFlipped ? NSMaxY(button.bounds) : NSMinY(button.bounds));
    [menu popUpMenuPositioningItem:nil atLocation:origin inView:button];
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
    alert.messageText = UI(MAC_ALLOW_CAPTURE);
    alert.informativeText = UI(MAC_CAPTURE_INSTRUCTIONS);
    [alert addButtonWithTitle:UI(MAC_OPEN_SETTINGS)];
    [alert addButtonWithTitle:UI(CANCEL)];
    if (alert.runModal == NSAlertFirstButtonReturn)
        [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:
            @"x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture"]];
    return NO;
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
    TCUpdateStatusIcon(self.item.button, self.recorder != nil);
    if (!self.quitting)
        [self.controls showToolbar:self.toolbarVisible];
}

// Deliver the completed movie even if a display was disconnected mid-recording.
- (void)movieReady:(NSURL *)file area:(NSRect)area error:(NSError *)error {
    BOOL displayChanged = self.recorder.displayChanged;
    BOOL cancelled = self.recorder.cancelled;
    [self.controls hideRecording];
    self.recorder = nil;
    [self restore];
    if (file || ((displayChanged || cancelled) && !error))
        [self.controls publishMovie:file area:area copy:file && TCCopyMovies() displayChanged:displayChanged];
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
    self.controls.audioEnabled = TCRecordAudio();
    TCUpdateStatusIcon(self.item.button, YES);
    __weak TCApp *weakSelf = self;
    self.recorder.started = ^{
        if (!weakSelf.recorder.stopping)
            [weakSelf.controls showRecording:area border:region];
    };
    self.recorder.audioIssue = ^(NSString *message, BOOL enabled) {
        weakSelf.controls.audioEnabled = enabled;
        [weakSelf.controls notice:message area:area];
    };
    self.recorder.finished = ^(NSURL *file, NSError *error) { [weakSelf movieReady:file area:area error:error]; };
    [self.recorder start:displays area:area folder:TCMovieFolder() audio:self.controls.audioEnabled];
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
    self.selector.completed = ^(NSImage *image, NSRect area, NSError *error) {
        [weakSelf endSelection];
        [weakSelf restore];
        if (image)
            [weakSelf.controls publishScreenshot:image area:area];
        else if (error)
            [NSApp presentError:error];
    };
    [TCDisplay freeze:^(NSArray<TCDisplay *> *displays, NSError *error) {
        TCSelector *selector = session;
        if (!selector || selector != weakSelf.selector)
            return;
        if (!displays) {
            [selector cancel];
            [NSApp presentError:error ?: TCError(UI(MAC_SCREEN_CAPTURE_FAILED))];
            return;
        }
        selector.selected = ^(NSRect area, BOOL region) { [weakSelf record:displays area:area region:region]; };
        [selector show:displays recording:recording];
    }];
}

// Coalesce repeated stop requests until the writer has finished.
- (void)stopRecording {
    if (self.recorder && !self.recorder.stopping) {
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
        else if (action == TCToggleAudio && !self.recorder.stopping) {
            self.controls.audioEnabled = !self.controls.audioEnabled;
            [self.recorder setAudioEnabled:self.controls.audioEnabled];
        }
        else if (action == TCDiscardRecording && !self.recorder.stopping) {
            [self.controls hideRecording];
            [self.recorder cancel];
        }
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
    if (self.selector) {
        [self.selector cancel];
    } else if (!self.recorder) {
        [self restore];
    } else if ([self.recorder checkDisplays]) {
        [self stopRecording];
    }
}

// Never leave an inactive fullscreen overlay blocking the desktop.
- (void)applicationDidResignActive:(NSNotification *)notification {
    [self.selector resignActive];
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
