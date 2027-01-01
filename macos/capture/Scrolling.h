#pragma once
#import <AppKit/AppKit.h>

@class TCDisplay, TCScreenshotTools;

@interface TCScrolling : NSObject
@property(copy) void (^completed)(NSImage *image, NSError *error);
- (void)start:(TCDisplay *)display area:(NSRect)area border:(NSWindow *)border tools:(TCScreenshotTools *)tools;
- (BOOL)handleKey:(NSEvent *)event;
- (void)close;
@end
