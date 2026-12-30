#import "TiCap.h"
#import <Carbon/Carbon.h>
#import <ServiceManagement/ServiceManagement.h>

// Use the app's preferred language for menus, controls and feedback.
NSString *TCLabel(NSString *chinese, NSString *english) {
    NSString *language = NSBundle.mainBundle.preferredLocalizations.firstObject;
    return [language hasPrefix:@"zh"] ? chinese : english;
}

// Read the shared build stamp or the release version from the application bundle.
NSString *TCVersion(void) {
    return [NSBundle.mainBundle objectForInfoDictionaryKey:@"TiCapVersion"] ?: @"";
}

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

@interface TCPreferences ()
- (void)handleShortcut:(TCAction)action;
@end

// Carbon hotkeys need no global event tap or Accessibility permission.
static OSStatus hotkey(EventHandlerCallRef next, EventRef event, void *context) {
    EventHotKeyID key;
    OSStatus result = GetEventParameter(event, kEventParamDirectObject, typeEventHotKeyID, NULL,
                                         sizeof(key), NULL, &key);
    if (result != noErr || key.signature != 'TCAP')
        return eventNotHandledErr;
    TCPreferences *preferences = (__bridge TCPreferences *)context;
    [preferences handleShortcut:key.id];
    return noErr;
}

@implementation TCPreferences {
    EventHotKeyRef _keys[4];
    NSWindow *_window;
    NSTextField *_folder;
    NSButton *_binding;
    id _monitor;
}

// Resolve one binding from defaults without changing a previously saved combination.
- (NSDictionary *)binding:(TCAction)action {
    NSString *key = [NSString stringWithFormat:@"Shortcut%ld", (long)action];
    NSDictionary *saved = [NSUserDefaults.standardUserDefaults dictionaryForKey:key];
    if (saved)
        return saved;
    NSArray *codes = @[@(kVK_ANSI_S), @(kVK_ANSI_R), @(kVK_ANSI_H)];
    return @{@"key":codes[action - 1], @"mods":@(controlKey | optionKey),
             @"name":@[@"⌃⌥S", @"⌃⌥R", @"⌃⌥H"][action - 1]};
}

// Show a conflict explicitly if a different application registered the key first.
- (NSString *)shortcut:(TCAction)action {
    NSString *label = [self binding:action][@"name"];
    return _keys[action] ? label : [label stringByAppendingString:@" ⚠"];
}

// Reserve a new combination before replacing the current one.
- (BOOL)registerKey:(TCAction)action binding:(NSDictionary *)value {
    EventHotKeyID identifier = {'TCAP', (UInt32)action};
    EventHotKeyRef ref = NULL;
    if (RegisterEventHotKey([value[@"key"] unsignedIntValue], [value[@"mods"] unsignedIntValue],
                            identifier, GetApplicationEventTarget(), 0, &ref) != noErr)
        return NO;
    if (_keys[action])
        UnregisterEventHotKey(_keys[action]);
    _keys[action] = ref;
    return YES;
}

// Register only the three named shortcuts, including while the toolbar is hidden.
- (void)registerShortcuts {
    EventTypeSpec type = {kEventClassKeyboard, kEventHotKeyPressed};
    InstallApplicationEventHandler(hotkey, 1, &type, (__bridge void *)self, NULL);
    for (NSInteger i = TCShot; i <= TCToggle; ++i)
        [self registerKey:i binding:[self binding:i]];
}

// Stop listening for a replacement key when the sheet loses focus or closes.
- (void)endBinding {
    if (_monitor)
        [NSEvent removeMonitor:_monitor];
    _monitor = nil;
    if (_binding)
        _binding.title = [self shortcut:_binding.tag];
    _binding = nil;
}

// A shortcut already registered by TiCap should not start capture while rebinding.
- (void)handleShortcut:(TCAction)action {
    if (!_binding)
        self.action(action);
    else if (_binding.tag == action)
        [self endBinding];
    else {
        NSBeep();
        _binding.title = TCLabel(@"快捷键冲突", @"Shortcut in use");
    }
}

// Accept a modified alphanumeric shortcut and provide feedback on conflicts.
- (void)chooseShortcut:(NSButton *)button {
    [self endBinding];
    _binding = button;
    button.title = TCLabel(@"按下新快捷键", @"Press shortcut");
    __weak TCPreferences *weakSelf = self;
    _monitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown handler:^NSEvent *(NSEvent *event) {
        TCPreferences *prefs = weakSelf;
        if (!prefs)
            return event;
        if (event.keyCode != kVK_Escape) {
            NSString *letter = event.charactersIgnoringModifiers.uppercaseString;
            NSEventModifierFlags flags = event.modifierFlags;
            UInt32 mods = 0;
            NSMutableString *name = [NSMutableString string];
            if (flags & NSEventModifierFlagControl) { mods |= controlKey; [name appendString:@"⌃"]; }
            if (flags & NSEventModifierFlagOption) { mods |= optionKey; [name appendString:@"⌥"]; }
            if (flags & NSEventModifierFlagCommand) { mods |= cmdKey; [name appendString:@"⌘"]; }
            if (!mods || letter.length != 1 || ![NSCharacterSet.alphanumericCharacterSet characterIsMember:[letter characterAtIndex:0]]) {
                NSBeep();
                return nil;
            }
            if (flags & NSEventModifierFlagShift) { mods |= shiftKey; [name appendString:@"⇧"]; }
            [name appendString:letter];
            NSDictionary *binding = @{@"key":@(event.keyCode), @"mods":@(mods), @"name":name};
            if ([prefs registerKey:button.tag binding:binding]) {
                NSString *key = [NSString stringWithFormat:@"Shortcut%ld", (long)button.tag];
                [NSUserDefaults.standardUserDefaults setObject:binding forKey:key];
            } else {
                NSBeep();
                button.title = TCLabel(@"快捷键冲突", @"Shortcut in use");
                return nil;
            }
        }
        [prefs endBinding];
        return nil;
    }];
}

// Choose a folder for future recordings or restore the default destination.
- (void)chooseFolder:(NSButton *)sender {
    [self endBinding];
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
- (void)windowDidResignKey:(NSNotification *)note { [self endBinding]; }

// Hide settings before capturing the desktop.
- (void)hide {
    [self endBinding];
    [_window orderOut:nil];
}

// Build a small native settings panel once, preserving user choices between launches.
- (void)show {
    [NSApp activate];
    if (!_window) {
        _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 430, 306)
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
        NSArray *names = @[TCLabel(@"截图", @"Screenshot"), TCLabel(@"开始或停止录屏", @"Start or stop recording"),
                           TCLabel(@"切换浮窗", @"Toggle toolbar")];
        for (NSInteger i = TCShot; i <= TCToggle; ++i) {
            NSTextField *label = [NSTextField labelWithString:names[i - 1]];
            [label.widthAnchor constraintEqualToConstant:200].active = YES;
            NSButton *button = [NSButton buttonWithTitle:[self shortcut:i] target:self action:@selector(chooseShortcut:)];
            button.tag = i;
            [button.widthAnchor constraintEqualToConstant:155].active = YES;
            [stack addArrangedSubview:[NSStackView stackViewWithViews:@[label, button]]];
        }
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
        NSButton *login = [NSButton checkboxWithTitle:TCLabel(@"登录时启动", @"Launch at login") target:self action:@selector(login:)];
        login.state = SMAppService.mainAppService.status == SMAppServiceStatusEnabled;
        [stack addArrangedSubview:login];
        _window.contentView = stack;
    }
    [_window makeKeyAndOrderFront:nil];
}
@end
