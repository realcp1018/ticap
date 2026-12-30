#pragma once
#import <AppKit/AppKit.h>

@class TCDisplay;

CGSize TCRecordingSize(NSArray<TCDisplay *> *displays, NSRect area);

@interface TCRecorder : NSObject
@property(copy) void (^started)(void);
@property(copy) void (^finished)(NSURL *file, NSError *error);
@property(readonly) BOOL stopping, displayChanged, cancelled;
- (void)start:(NSArray<TCDisplay *> *)displays area:(NSRect)area folder:(NSURL *)folder;
- (BOOL)checkDisplays;
- (void)stop;
- (void)cancel;
@end
