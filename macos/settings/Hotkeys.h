#pragma once
#import <AppKit/AppKit.h>
#import "TiCap.h"

@interface TCHotkeys : NSObject
@property(copy) void (^action)(TCAction);
- (void)registerShortcuts;
- (NSString *)shortcut:(TCAction)action;
- (void)addRowsTo:(NSStackView *)stack;
- (void)endBinding;
@end
