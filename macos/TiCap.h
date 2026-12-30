#pragma once
#import <AppKit/AppKit.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include "../common/toolbar.h"

typedef NS_ENUM(NSInteger, TCAction) { TCShot = 1, TCRecord, TCToggle, TCSettings, TCQuit };
typedef NS_ENUM(NSInteger, TCTool) { TCNone, TCMosaic, TCShape, TCArrow, TCText, TCUndo, TCCancel, TCCopy };

// Flip AppKit's upward Y axis for the shared toolbar calculations.
static inline ToolbarRect TCToolbarRect(NSRect rect) {
    return (ToolbarRect){NSMinX(rect), -NSMaxY(rect), NSMaxX(rect), -NSMinY(rect)};
}

extern NSString *const TCAppTip;
NSString *TCLabel(NSString *chinese, NSString *english);
NSString *TCVersion(void);
NSURL *TCMovieFolder(void);
BOOL TCCopyMovies(void);
NSScreen *TCScreenAt(NSPoint point);
NSRect TCDesktopBounds(void);
NSRect TCDragSelection(NSPoint start, NSPoint end, NSRect desktop);
NSPoint TCTipOrigin(NSRect work, NSRect bar, NSRect other, NSRect button, NSSize size);
NSError *TCError(NSString *message);
NSImage *TCBitmap(NSSize size, CGFloat scale, void (^draw)(void));
NSButton *TCButton(NSString *symbol, NSString *hint, id target, SEL action, NSInteger tag);
NSView *TCGrip(void);

@interface TCBarPanel : NSPanel
@property(weak) NSPanel *otherRow;
@end

TCBarPanel *TCBar(NSSize size);

@interface TCDisplay : NSObject
@property(strong) SCContentFilter *filter;
@property NSRect frame;
@property CGFloat scale;
@property(strong) NSImage *image;
+ (void)freeze:(void (^)(NSArray<TCDisplay *> *, NSError *))completion;
@end

CGSize TCRecordingSize(NSArray<TCDisplay *> *displays, NSRect area);

@interface TCPreferences : NSObject <NSWindowDelegate>
@property(copy) void (^action)(TCAction);
- (void)registerShortcuts;
- (void)show;
- (void)hide;
- (NSString *)shortcut:(TCAction)action;
@end

@interface TCControls : NSObject
@property(copy) void (^action)(TCAction);
- (void)showToolbar:(BOOL)visible;
- (void)showRecording:(NSRect)area border:(BOOL)border;
- (void)hideRecording;
- (void)notice:(NSString *)text;
@end

@interface TCEditor : NSObject
@property(copy) void (^changed)(void);
@property(copy) void (^brushChanged)(CGFloat size);
@property(copy) void (^action)(TCTool);
@property(readonly) NSImage *image;
@property(readonly) TCTool tool;
@property(readonly) NSRect area;
- (instancetype)initWithArea:(NSRect)area displays:(NSArray<TCDisplay *> *)displays;
- (void)showToolsOn:(NSScreen *)screen;
- (void)beginResize;
- (void)resizeTo:(NSRect)area;
- (void)drawInArea:(NSRect)area;
- (BOOL)fieldBorderAt:(NSPoint)point;
- (void)hoverTextAt:(NSPoint)point;
- (void)mouseDown:(NSPoint)point view:(NSView *)view;
- (void)drag:(NSPoint)point shift:(BOOL)shift finished:(BOOL)finished;
- (BOOL)finishText;
- (BOOL)escape;
- (void)undo;
- (void)close;
@end

@interface TCSelector : NSObject
@property(copy) void (^selected)(NSRect area, BOOL region);
@property(copy) void (^completed)(NSImage *image);
- (void)show:(NSArray<TCDisplay *> *)displays recording:(BOOL)recording;
- (void)cancel;
@end

@interface TCRecorder : NSObject <SCStreamDelegate, SCStreamOutput>
@property(copy) void (^started)(void);
@property(copy) void (^finished)(NSURL *file, NSError *error);
- (void)start:(NSArray<TCDisplay *> *)displays area:(NSRect)area folder:(NSURL *)folder;
- (void)stop;
@end
