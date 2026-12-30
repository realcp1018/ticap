#pragma once
#import <AppKit/AppKit.h>

@class SCContentFilter;

NSRect TCDesktopBounds(void);
NSError *TCError(NSString *message);
NSImage *TCBitmap(NSSize size, CGFloat scale, void (^draw)(void));

@interface TCDisplay : NSObject
@property(strong) SCContentFilter *filter;
@property NSRect frame;
@property CGFloat scale;
@property(strong) NSImage *image;
+ (void)freeze:(void (^)(NSArray<TCDisplay *> *, NSError *))completion;
@end
