#pragma once
#import <AppKit/AppKit.h>
#import "ui/ScreenshotTools.h"

@class TCDisplay;

@interface TCEditor : NSObject
@property(weak) NSArray<NSWindow *> *overlays;
@property(copy) void (^changed)(void);
@property(copy) void (^brushChanged)(CGFloat size);
@property(copy) void (^action)(TCTool);
@property(readonly) NSImage *image;
@property(readonly) TCTool tool;
@property(readonly) TCScreenshotTools *tools;
@property(readonly) NSRect area;
- (instancetype)initWithArea:(NSRect)area displays:(NSArray<TCDisplay *> *)displays;
- (void)showTools;
- (void)beginResize;
- (void)resizeTo:(NSRect)area;
- (void)drawInArea:(NSRect)area window:(NSWindow *)window;
- (BOOL)fieldBorderAt:(NSPoint)point;
- (void)hoverTextAt:(NSPoint)point;
- (void)mouseDown:(NSPoint)point view:(NSView *)view;
- (void)drag:(NSPoint)point shift:(BOOL)shift finished:(BOOL)finished;
- (void)finishStroke;
- (BOOL)finishText;
- (BOOL)escape;
- (void)undo;
- (void)close;
@end
