#import "Preferences.h"
#import "Hotkeys.h"
#import "TiCap.h"
#import <ServiceManagement/ServiceManagement.h>

// Keep an explicit destination or use the current user's Movies folder.
NSURL *TCMovieFolder(void) {
    NSURL *folder = [NSUserDefaults.standardUserDefaults URLForKey:@"MovieFolder"];
    if (!folder) {
        folder = [NSFileManager.defaultManager URLsForDirectory:NSMoviesDirectory inDomains:NSUserDomainMask].firstObject;
        folder = [folder URLByAppendingPathComponent:@"TiCap" isDirectory:YES];
    }
    return folder;
}

// Copy a file URL by default, never the video contents.
BOOL TCCopyMovies(void) {
    return ![NSUserDefaults.standardUserDefaults boolForKey:@"SkipMovieClipboard"];
}

// Match the Windows retention range and default.
static NSInteger retentionDays(void) {
    NSInteger days = [NSUserDefaults.standardUserDefaults integerForKey:@"CleanupDays"];
    return days >= 1 && days <= 365 ? days : 7;
}

// Report disabled cleanup without losing the interval shown in Settings.
NSInteger TCCleanupDays(void) {
    return [NSUserDefaults.standardUserDefaults boolForKey:@"CleanOnStartup"] ? retentionDays() : 0;
}

@implementation TCPreferences {
    TCHotkeys *_hotkeys;
    NSWindow *_window;
    NSTextField *_folder, *_days;
}

// Share the application's active shortcuts with the settings window.
- (instancetype)initWithHotkeys:(TCHotkeys *)hotkeys {
    if ((self = [super init]))
        _hotkeys = hotkeys;
    return self;
}

// Suppress global actions while settings or its folder picker owns keyboard focus.
- (BOOL)isActive { return [_window isKeyWindow] || [_window.attachedSheet isKeyWindow]; }

// Choose a folder for future recordings or restore the default destination.
- (void)chooseFolder:(NSButton *)sender {
    [_hotkeys endBinding];
    if (sender.tag == 1) {
        [NSUserDefaults.standardUserDefaults removeObjectForKey:@"MovieFolder"];
        _folder.stringValue = TCMovieFolder().path;
        return;
    }
    NSOpenPanel *picker = [NSOpenPanel openPanel];
    picker.canChooseFiles = NO;
    picker.canChooseDirectories = YES;
    picker.canCreateDirectories = YES;
    picker.allowsMultipleSelection = NO;
    picker.directoryURL = TCMovieFolder();
    [picker beginSheetModalForWindow:_window completionHandler:^(NSModalResponse result) {
        if (result == NSModalResponseOK) {
            [NSUserDefaults.standardUserDefaults setURL:picker.URL forKey:@"MovieFolder"];
            self->_folder.stringValue = picker.URL.path;
        }
    }];
}

// Toggle video clipboard delivery independently from screenshots.
- (void)copyMovies:(NSButton *)sender {
    [NSUserDefaults.standardUserDefaults setBool:sender.state != NSControlStateValueOn forKey:@"SkipMovieClipboard"];
}

// Leave the saved interval intact when cleanup is disabled.
- (void)toggleCleanup:(NSButton *)sender {
    _days.enabled = sender.state == NSControlStateValueOn;
    [NSUserDefaults.standardUserDefaults setBool:_days.enabled forKey:@"CleanOnStartup"];
}

// Step the field editor's current value and let Return or focus loss save it.
- (BOOL)control:(NSControl *)control textView:(NSTextView *)input doCommandBySelector:(SEL)command {
    if (control != _days || (command != @selector(moveUp:) && command != @selector(moveDown:)))
        return NO;
    NSInteger days = input.string.intValue;
    days += command == @selector(moveUp:) ? 1 : -1;
    [input insertText:@(MAX(1, MIN(365, days))).stringValue replacementRange:NSMakeRange(0, input.string.length)];
    [input selectAll:nil];
    return YES;
}

// Reject partial numbers and restore the previous interval on invalid input.
- (void)saveRetention:(NSTextField *)sender {
    NSInteger days = sender.integerValue;
    if (days >= 1 && days <= 365 && [sender.stringValue rangeOfString:@"^[0-9]{1,3}$"
        options:NSRegularExpressionSearch].location != NSNotFound) {
        [NSUserDefaults.standardUserDefaults setInteger:days forKey:@"CleanupDays"];
    } else {
        sender.integerValue = retentionDays();
        NSAlert *alert = [NSAlert new];
        alert.messageText = TCLabel(@"请输入 1 到 365 之间的整数", @"Enter a whole number from 1 to 365.");
        [alert beginSheetModalForWindow:_window completionHandler:nil];
    }
}

// Ask macOS to manage launch at login for this application bundle.
- (void)login:(NSButton *)sender {
    SMAppService *service = SMAppService.mainAppService;
    NSError *error = nil;
    if (sender.state == NSControlStateValueOn)
        [service registerAndReturnError:&error];
    else
        [service unregisterAndReturnError:&error];
    sender.state = service.status == SMAppServiceStatusEnabled;
    if (error)
        [NSApp presentError:error];
    else if (service.status == SMAppServiceStatusRequiresApproval)
        [SMAppService openSystemSettingsLoginItems];
}

// Release temporary keyboard handling when the settings window loses focus.
- (void)windowDidResignKey:(NSNotification *)note { [_hotkeys endBinding]; }

// End active retention editing before the settings window closes.
- (BOOL)windowShouldClose:(NSWindow *)window {
    [window makeFirstResponder:nil];
    return !window.attachedSheet;
}

// Hide settings before capturing the desktop.
- (void)hide {
    [_hotkeys endBinding];
    [_window orderOut:nil];
}

// Rebuild the settings labels while keeping registered shortcuts alive.
- (void)refreshLanguage {
    BOOL visible = _window.visible;
    [self hide];
    [_window close];
    _window = nil;
    if (visible)
        [self show];
}

// Build a small native settings panel once, preserving user choices between launches.
- (void)show {
    [NSApp activate];
    if (!_window) {
        _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 430, 342)
            styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
            backing:NSBackingStoreBuffered defer:NO];
        _window.title = [NSString stringWithFormat:@"TiCap %@ · %@", TCVersion(), TCLabel(@"设置", @"Settings")];
        _window.releasedWhenClosed = NO;
        _window.delegate = self;
        [_window center];
        NSStackView *stack = [[NSStackView alloc] initWithFrame:_window.contentView.bounds];
        stack.orientation = NSUserInterfaceLayoutOrientationVertical;
        stack.alignment = NSLayoutAttributeLeading;
        stack.spacing = 10;
        stack.edgeInsets = NSEdgeInsetsMake(18, 22, 18, 22);
        [_hotkeys addRowsTo:stack];
        _folder = [NSTextField labelWithString:TCMovieFolder().path];
        _folder.lineBreakMode = NSLineBreakByTruncatingMiddle;
        [_folder.widthAnchor constraintEqualToConstant:380].active = YES;
        [stack addArrangedSubview:_folder];
        NSButton *choose = [NSButton buttonWithTitle:TCLabel(@"选择录屏目录…", @"Recording folder…")
            target:self action:@selector(chooseFolder:)];
        NSButton *reset = [NSButton buttonWithTitle:TCLabel(@"恢复默认", @"Reset") target:self action:@selector(chooseFolder:)];
        reset.tag = 1;
        [stack addArrangedSubview:[NSStackView stackViewWithViews:@[choose, reset]]];
        NSButton *copy = [NSButton checkboxWithTitle:TCLabel(@"录屏后复制文件到剪贴板", @"Copy recording to clipboard")
            target:self action:@selector(copyMovies:)];
        copy.state = TCCopyMovies();
        [stack addArrangedSubview:copy];
        NSButton *cleanup = [NSButton checkboxWithTitle:TCLabel(@"启动时将超过", @"At startup, trash recordings older than")
            target:self action:@selector(toggleCleanup:)];
        cleanup.state = [NSUserDefaults.standardUserDefaults boolForKey:@"CleanOnStartup"];
        _days = [NSTextField textFieldWithString:@""];
        _days.delegate = self;
        _days.integerValue = retentionDays();
        _days.enabled = cleanup.state == NSControlStateValueOn;
        _days.alignment = NSTextAlignmentCenter;
        _days.target = self;
        _days.action = @selector(saveRetention:);
        [_days.cell setSendsActionOnEndEditing:YES];
        [_days.widthAnchor constraintEqualToConstant:44].active = YES;
        NSTextField *suffix = [NSTextField labelWithString:TCLabel(@"天的录屏移至废纸篓", @"days")];
        [stack addArrangedSubview:[NSStackView stackViewWithViews:@[cleanup, _days, suffix]]];
        NSButton *login = [NSButton checkboxWithTitle:TCLabel(@"登录时启动", @"Launch at login") target:self action:@selector(login:)];
        login.state = SMAppService.mainAppService.status == SMAppServiceStatusEnabled;
        [stack addArrangedSubview:login];
        _window.contentView = stack;
    }
    [_window makeKeyAndOrderFront:nil];
}
@end
