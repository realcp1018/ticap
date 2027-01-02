#pragma once
#import <AppKit/AppKit.h>
#import "TiCap.h"

@interface TCControls : NSObject
@property(copy) void (^action)(TCAction);
@property(nonatomic) BOOL audioEnabled;
- (void)refreshLanguage;
- (void)showToolbar:(BOOL)visible;
- (void)showRecording:(NSRect)area border:(BOOL)border;
- (void)revealRecording;
- (void)hideRecording;
- (void)notice:(NSString *)text area:(NSRect)area;
- (void)publishScreenshot:(NSImage *)image area:(NSRect)area;
- (void)publishMovie:(NSURL *)file area:(NSRect)area copy:(BOOL)copy displayChanged:(BOOL)displayChanged;
@end
