#pragma once
#import <AppKit/AppKit.h>

@class TCDisplay;

CGSize TCRecordingSize(NSArray<TCDisplay *> *displays, NSRect area);

@interface TCRecorder : NSObject
@property(copy) void (^started)(void);
@property(copy) void (^audioIssue)(NSString *message, BOOL enabled);
@property(copy) void (^finished)(NSURL *file, NSError *error);
@property(readonly) BOOL stopping, displayChanged, cancelled;
- (void)start:(NSArray<TCDisplay *> *)displays area:(NSRect)area folder:(NSURL *)folder audio:(BOOL)audio;
- (void)setAudioEnabled:(BOOL)enabled;
- (BOOL)checkDisplays;
- (void)stop;
- (void)cancel;
@end
