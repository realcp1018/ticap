#pragma once
#import <AppKit/AppKit.h>

typedef NS_ENUM(NSInteger, TCTool) {
    TCNone, TCMosaic, TCRectangle, TCEllipse, TCArrow, TCText, TCScroll, TCUndo, TCCancel, TCCopy
};

NSBezierPath *TCArrowPath(NSPoint start, NSPoint tip, CGFloat width, BOOL snap, NSSize bounds);

@protocol TCScreenshotToolsDelegate <NSObject>
- (void)pressTool:(TCTool)tool;
- (void)toolOptionsChanged;
@end

@interface TCScreenshotTools : NSObject
@property(weak) id<TCScreenshotToolsDelegate> delegate;
@property(readonly) TCTool tool;
@property(readonly) CGFloat brush, grain, line, font;
@property(readonly) NSColor *color;
@property(readonly) NSRect scrollBounds;
@property(copy) void (^scrollAction)(TCTool);
- (void)lockForScrolling;
- (void)selectTool:(TCTool)tool;
- (void)setTextColor:(NSColor *)color size:(CGFloat)size;
- (void)enableUndo:(BOOL)enabled;
- (void)showForArea:(NSRect)area;
- (void)positionForArea:(NSRect)area;
- (void)hideOptions;
- (void)hide;
@end
