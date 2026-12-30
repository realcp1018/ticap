#pragma once
#import <AppKit/AppKit.h>

@class TCHotkeys;

@protocol TCStatusMenuTarget <NSObject>
- (void)changeLanguage:(NSMenuItem *)item;
- (void)menuAction:(NSMenuItem *)item;
@end

void TCUpdateStatusIcon(NSStatusBarButton *button, BOOL recording);
NSMenu *TCStatusMenu(id<TCStatusMenuTarget> target, TCHotkeys *hotkeys, BOOL toolbarVisible, BOOL recording, BOOL busy);
