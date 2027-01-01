#import "StatusMenu.h"
#import "TiCap.h"
#import "settings/Hotkeys.h"

// Switch the menu bar icon while a recording is starting or running.
void TCUpdateStatusIcon(NSStatusBarButton *button, BOOL recording) {
    NSImage *icon = [NSImage imageWithSystemSymbolName:recording ? @"stop.circle.fill" : @"camera.viewfinder"
        accessibilityDescription:@"TiCap"];
    icon.template = YES;
    button.image = icon;
    button.toolTip = recording ? UI(RECORDING_TRAY_TIP) : @"TiCap";
}

// Build labels at menu-open time so shortcut edits and recording state are current.
NSMenu *TCStatusMenu(id<TCStatusMenuTarget> target, TCHotkeys *hotkeys, BOOL toolbarVisible, BOOL recording, BOOL busy) {
    NSMenu *menu = [[NSMenu alloc] initWithTitle:@"TiCap"];
    menu.autoenablesItems = NO;
    NSMenuItem *version = [menu addItemWithTitle:[@"TiCap " stringByAppendingString:TCVersion()] action:nil keyEquivalent:@""];
    version.enabled = NO;
    [menu addItem:NSMenuItem.separatorItem];
    NSArray *labels = @[UI(SCREENSHOT),
        recording ? UI(MAC_STOP_AND_SAVE) : UI(RECORD),
        toolbarVisible ? UI(HIDE_TOOLBAR) : UI(SHOW_TOOLBAR),
        UI(MAC_SETTINGS_MENU), UI(QUIT)];
    for (NSInteger i = TCShot; i <= TCQuit; ++i) {
        if (i == TCSettings || i == TCQuit)
            [menu addItem:NSMenuItem.separatorItem];
        if (i == TCSettings) {
            NSMenuItem *language = [menu addItemWithTitle:UI(LANGUAGE) action:nil keyEquivalent:@""];
            language.enabled = !busy && !recording && !NSApp.keyWindow.sheetParent;
            language.submenu = [[NSMenu alloc] initWithTitle:language.title];
            for (int index = 0; index < TC_LANGUAGE_COUNT; ++index) {
                NSString *name = tcStrings[index][TC_TEXT_LANGUAGE_NAME];
                NSMenuItem *choice = [language.submenu addItemWithTitle:name action:@selector(changeLanguage:) keyEquivalent:@""];
                choice.target = target;
                choice.tag = index;
                choice.state = index == tcLanguage;
            }
        }
        NSString *title = labels[i - 1];
        NSString *shortcut = i <= TCToggle ? [hotkeys shortcut:i] : nil;
        if (shortcut.length)
            title = [NSString stringWithFormat:@"%@    %@", title, shortcut];
        NSMenuItem *item = [menu addItemWithTitle:title action:@selector(menuAction:) keyEquivalent:@""];
        item.tag = i;
        item.target = target;
        item.enabled = i == TCQuit || (!busy && (!recording || i == TCRecord));
    }
    return menu;
}
