#pragma once
#import <AppKit/AppKit.h>

@class TCDisplay;

NSRect TCDragSelection(NSPoint start, NSPoint end, NSRect desktop);

@interface TCSelector : NSObject
@property(copy) void (^selected)(NSRect area, BOOL region);
@property(copy) void (^completed)(NSImage *image, NSRect area, NSError *error);
- (void)show:(NSArray<TCDisplay *> *)displays recording:(BOOL)recording;
- (void)resignActive;
- (void)cancel;
@end
