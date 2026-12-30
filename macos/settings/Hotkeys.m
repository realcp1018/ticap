#import "Hotkeys.h"
#import <Carbon/Carbon.h>

@interface TCHotkeys ()
- (void)handleShortcut:(TCAction)action;
@end

// Carbon hotkeys need no global event tap or Accessibility permission.
static OSStatus hotkey(EventHandlerCallRef next, EventRef event, void *context) {
    EventHotKeyID key;
    OSStatus result = GetEventParameter(event, kEventParamDirectObject, typeEventHotKeyID, NULL,
                                         sizeof(key), NULL, &key);
    if (result != noErr || key.signature != 'TCAP')
        return eventNotHandledErr;
    TCHotkeys *hotkeys = (__bridge TCHotkeys *)context;
    [hotkeys handleShortcut:key.id];
    return noErr;
}

// Display physical function keys and navigation keys without inserting control characters.
static NSString *shortcutKeyName(NSEvent *event) {
    switch (event.keyCode) {
        case kVK_Return: return @"↩";
        case kVK_ANSI_KeypadEnter: return @"⌤";
        case kVK_Tab: return @"⇥";
        case kVK_Space: return @"␣";
        case kVK_Delete: return @"⌫";
        case kVK_ForwardDelete: return @"⌦";
        case kVK_Escape: return @"⎋";
        case kVK_LeftArrow: return @"←";
        case kVK_RightArrow: return @"→";
        case kVK_UpArrow: return @"↑";
        case kVK_DownArrow: return @"↓";
        case kVK_Home: return @"↖";
        case kVK_End: return @"↘";
        case kVK_PageUp: return @"⇞";
        case kVK_PageDown: return @"⇟";
    }
    NSString *key = event.charactersIgnoringModifiers;
    if (key.length == 1) {
        unichar c = [key characterAtIndex:0];
        if (c >= NSF1FunctionKey && c <= NSF35FunctionKey)
            return [NSString stringWithFormat:@"F%d", c - NSF1FunctionKey + 1];
    }
    key = [event charactersByApplyingModifiers:0] ?: key;
    return key.length == 1 && ![NSCharacterSet.controlCharacterSet characterIsMember:[key characterAtIndex:0]]
        ? key.uppercaseString : nil;
}

// Check enabled system shortcuts that Carbon may also let an application register.
static BOOL systemShortcut(UInt32 code, UInt32 mods) {
    CFArrayRef shortcuts = NULL;
    if (CopySymbolicHotKeys(&shortcuts) != noErr)
        return NO;
    NSArray *keys = CFBridgingRelease(shortcuts);
    for (NSDictionary *key in keys) {
        if ([key[(__bridge NSString *)kHISymbolicHotKeyEnabled] boolValue] &&
            [key[(__bridge NSString *)kHISymbolicHotKeyCode] unsignedIntValue] == code &&
            [key[(__bridge NSString *)kHISymbolicHotKeyModifiers] unsignedIntValue] == mods)
            return YES;
    }
    return NO;
}

@implementation TCHotkeys {
    EventHotKeyRef _keys[4];
    NSButton *_binding;
    NSButton *_buttons[4], *_resets[4];
    id _monitor;
}

// Use the same action names in Settings and conflict messages.
- (NSString *)actionName:(TCAction)action {
    return @[TCLabel(@"截图", @"Screenshot"), TCLabel(@"开始或停止录屏", @"Start or stop recording"),
             TCLabel(@"切换浮窗", @"Toggle toolbar")][action - 1];
}

// Use the original combinations for both first launch and explicit resets.
- (NSDictionary *)defaultBinding:(TCAction)action {
    NSArray *codes = @[@(kVK_ANSI_S), @(kVK_ANSI_R), @(kVK_ANSI_H)];
    return @{@"key":codes[action - 1], @"mods":@(controlKey | optionKey),
             @"name":@[@"⌃⌥S", @"⌃⌥R", @"⌃⌥H"][action - 1]};
}

// An empty dictionary means the user explicitly disabled the shortcut.
- (NSDictionary *)binding:(TCAction)action {
    NSString *key = [NSString stringWithFormat:@"Shortcut%ld", (long)action];
    return [NSUserDefaults.standardUserDefaults dictionaryForKey:key] ?: [self defaultBinding:action];
}

// Show a conflict explicitly if a different application registered the key first.
- (NSString *)shortcut:(TCAction)action {
    NSDictionary *binding = [self binding:action];
    if (!binding.count)
        return nil;
    NSString *label = binding[@"name"];
    return _keys[action] ? label : [label stringByAppendingString:@" ⚠"];
}

// Reserve a new combination before replacing the current one.
- (BOOL)registerKey:(TCAction)action binding:(NSDictionary *)value {
    EventHotKeyID identifier = {'TCAP', (UInt32)action};
    EventHotKeyRef ref = NULL;
    UInt32 code = [value[@"key"] unsignedIntValue], mods = [value[@"mods"] unsignedIntValue];
    if (value.count && (systemShortcut(code, mods) ||
        RegisterEventHotKey(code, mods, identifier, GetApplicationEventTarget(), kEventHotKeyExclusive, &ref) != noErr))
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
    NSMutableArray *conflicts = [NSMutableArray array];
    for (NSInteger i = TCShot; i <= TCToggle; ++i) {
        if (![self registerKey:i binding:[self binding:i]])
            [conflicts addObject:[NSString stringWithFormat:@"%@    %@", [self actionName:i], [self shortcut:i]]];
    }
    if (conflicts.count) {
        NSAlert *alert = [NSAlert new];
        alert.messageText = TCLabel(@"以下快捷键被占用或不可用，请在设置中更换", @"Shortcuts unavailable. Change them in Settings.");
        alert.informativeText = [conflicts componentsJoinedByString:@"\n"];
        [NSApp activate];
        [alert runModal];
    }
}

// Switch each row between clearing a binding and restoring the default.
- (void)updateShortcut:(TCAction)action {
    NSString *label = [self shortcut:action];
    _buttons[action].title = label ?: TCLabel(@"未设置", @"Not set");
    _resets[action].title = label ? TCLabel(@"清除", @"Clear") : TCLabel(@"恢复默认", @"Reset");
    _resets[action].toolTip = label ? TCLabel(@"清除快捷键", @"Clear shortcut") :
        [NSString stringWithFormat:TCLabel(@"恢复默认快捷键（%@）", @"Restore default shortcut (%@)"),
            [self defaultBinding:action][@"name"]];
}

// Stop listening for a replacement key when the sheet loses focus or closes.
- (void)endBinding {
    if (_monitor)
        [NSEvent removeMonitor:_monitor];
    _monitor = nil;
    if (_binding)
        [self updateShortcut:_binding.tag];
    _binding = nil;
}

// Keep the old shortcut on conflict, including when restoring a default.
- (void)changeShortcut:(TCAction)action binding:(NSDictionary *)binding {
    [self endBinding];
    NSString *warning = nil;
    for (NSInteger i = TCShot; i <= TCToggle && binding.count; ++i) {
        NSDictionary *other = [self binding:i];
        if ([other[@"key"] isEqual:binding[@"key"]] && [other[@"mods"] isEqual:binding[@"mods"]]) {
            if (i != action)
                warning = [NSString stringWithFormat:TCLabel(@"该快捷键已用于「%@」", @"Already used by %@."), [self actionName:i]];
            else if (_keys[i])
                return;
        }
    }
    if (!warning && ![self registerKey:action binding:binding])
        warning = TCLabel(@"快捷键被占用或不可用，请更换。", @"This shortcut is in use or unavailable. Try another.");
    if (warning) {
        NSAlert *alert = [NSAlert new];
        alert.messageText = warning;
        [alert beginSheetModalForWindow:_buttons[action].window completionHandler:nil];
        return;
    }
    NSString *key = [NSString stringWithFormat:@"Shortcut%ld", (long)action];
    [NSUserDefaults.standardUserDefaults setObject:binding forKey:key];
    [self updateShortcut:action];
}

// Reuse the normal conflict checks for a one-click reset.
- (void)resetShortcut:(NSButton *)button {
    TCAction action = button.tag;
    [self changeShortcut:action binding:[self binding:action].count ? @{} : [self defaultBinding:action]];
}

// A shortcut already registered by TiCap should not start capture while rebinding.
- (void)handleShortcut:(TCAction)action {
    if (!_binding)
        self.action(action);
    else
        [self changeShortcut:_binding.tag binding:[self binding:action]];
}

// Accept one or two modifiers, with bare Escape to cancel and Delete to clear.
- (void)chooseShortcut:(NSButton *)button {
    [self endBinding];
    _binding = button;
    button.title = TCLabel(@"按下新快捷键", @"Press shortcut");
    __weak TCHotkeys *weakSelf = self;
    _monitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown | NSEventMaskLeftMouseDown
        handler:^NSEvent *(NSEvent *event) {
        TCHotkeys *hotkeys = weakSelf;
        if (!hotkeys || event.type == NSEventTypeLeftMouseDown) {
            [hotkeys endBinding];
            return event;
        }
        if (event.isARepeat)
            return nil;
        NSEventModifierFlags flags = event.modifierFlags;
        UInt32 mods = 0;
        NSMutableString *name = [NSMutableString string];
        if (flags & NSEventModifierFlagControl) { mods |= controlKey; [name appendString:@"⌃"]; }
        if (flags & NSEventModifierFlagOption) { mods |= optionKey; [name appendString:@"⌥"]; }
        if (flags & NSEventModifierFlagCommand) { mods |= cmdKey; [name appendString:@"⌘"]; }
        if (flags & NSEventModifierFlagShift) { mods |= shiftKey; [name appendString:@"⇧"]; }
        NSString *key = shortcutKeyName(event);
        if (!mods && event.keyCode == kVK_Escape)
            [hotkeys endBinding];
        else if (!mods && (event.keyCode == kVK_Delete || event.keyCode == kVK_ForwardDelete))
            [hotkeys changeShortcut:button.tag binding:@{}];
        else if (!mods || name.length > 2 || !key.length) {
            NSBeep();
            button.title = TCLabel(@"请用 1–2 个修饰键", @"Use 1–2 modifiers");
        } else {
            [name appendString:key];
            [hotkeys changeShortcut:button.tag binding:@{@"key":@(event.keyCode), @"mods":@(mods), @"name":name}];
        }
        return nil;
    }];
}

// Rebuild just the shortcut rows without changing the active registrations.
- (void)addRowsTo:(NSStackView *)stack {
    for (NSInteger i = TCShot; i <= TCToggle; ++i) {
        NSTextField *label = [NSTextField labelWithString:[self actionName:i]];
        [label.widthAnchor constraintEqualToConstant:158].active = YES;
        _buttons[i] = [NSButton buttonWithTitle:@"" target:self action:@selector(chooseShortcut:)];
        _resets[i] = [NSButton buttonWithTitle:@"" target:self action:@selector(resetShortcut:)];
        _buttons[i].tag = _resets[i].tag = i;
        [_buttons[i].widthAnchor constraintEqualToConstant:134].active = YES;
        [_resets[i].widthAnchor constraintEqualToConstant:76].active = YES;
        [self updateShortcut:i];
        [stack addArrangedSubview:[NSStackView stackViewWithViews:@[label, _buttons[i], _resets[i]]]];
    }
}
@end
