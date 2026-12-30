#import "StatusMenu.h"
#import "TiCap.h"
#import "settings/Hotkeys.h"

// Switch the menu bar icon while a recording is starting or running.
void TCUpdateStatusIcon(NSStatusBarButton *button, BOOL recording) {
    NSImage *icon = [NSImage imageWithSystemSymbolName:recording ? @"stop.circle.fill" : @"camera.viewfinder"
        accessibilityDescription:@"TiCap"];
    icon.template = YES;
    button.image = icon;
    button.toolTip = recording
        ? TCLabel(@"TiCap · 录屏中，单击显示录屏悬浮条", @"TiCap · Recording. Click to show controls.") : @"TiCap";
}

// Build labels at menu-open time so shortcut edits and recording state are current.
NSMenu *TCStatusMenu(id<TCStatusMenuTarget> target, TCHotkeys *hotkeys, BOOL toolbarVisible, BOOL recording, BOOL busy) {
    NSMenu *menu = [[NSMenu alloc] initWithTitle:@"TiCap"];
    menu.autoenablesItems = NO;
    NSMenuItem *version = [menu addItemWithTitle:[@"TiCap " stringByAppendingString:TCVersion()] action:nil keyEquivalent:@""];
    version.enabled = NO;
    [menu addItem:NSMenuItem.separatorItem];
    NSArray *labels = @[TCLabel(@"截图", @"Screenshot"),
        recording ? TCLabel(@"停止并保存", @"Stop and save") : TCLabel(@"录屏", @"Record"),
        toolbarVisible ? TCLabel(@"隐藏浮窗", @"Hide toolbar") : TCLabel(@"显示浮窗", @"Show toolbar"),
        TCLabel(@"设置…", @"Settings…"), TCLabel(@"退出 TiCap", @"Quit TiCap")];
    for (NSInteger i = TCShot; i <= TCQuit; ++i) {
        if (i == TCSettings || i == TCQuit)
            [menu addItem:NSMenuItem.separatorItem];
        if (i == TCSettings) {
            NSMenuItem *language = [menu addItemWithTitle:TCLabel(@"语言", @"Language") action:nil keyEquivalent:@""];
            language.enabled = !busy && !recording && !NSApp.keyWindow.sheetParent;
            language.submenu = [[NSMenu alloc] initWithTitle:language.title];
            for (NSString *code in @[@"zh-Hans", @"en"]) {
                NSString *name = [code isEqualToString:@"en"] ? @"English" : @"简体中文";
                NSMenuItem *choice = [language.submenu addItemWithTitle:name action:@selector(changeLanguage:) keyEquivalent:@""];
                choice.target = target;
                choice.representedObject = code;
                choice.state = [code isEqualToString:TCLabel(@"zh-Hans", @"en")];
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
