#import "capture/Desktop.h"
#import "capture/Editor.h"
#import "capture/Recorder.h"
#import "capture/RecordingFiles.h"
#import "capture/Scrolling.h"
#import "capture/Selector.h"
#import "ui/Toolbar.h"
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include "../common/selection.h"
#include "check.h"

void testLeaks(const char *suite);
void testFullscreenKeys(void);
void testClipboard(void);
void testRecordingOutput(BOOL interrupt);
TCScrolling *testScrolling(BOOL copy, BOOL interrupt);
SCStream *testStream(void);
@class TCMark;

// Send real toolbar commands without opening the floating panels.
@interface TCEditor (Tests) <TCScreenshotToolsDelegate>
@property(readonly) NSTextField *field;
@property(readonly) NSButton *removeButton;
- (void)controlTextDidChange:(NSNotification *)notification;
- (void)deleteText:(NSButton *)sender;
- (NSImage *)renderArea:(NSRect)area before:(TCMark *)stop;
@end

// Simulate a stream interruption without starting ScreenCaptureKit.
@interface TCRecorder (Tests) <SCStreamDelegate>
@end

// Exercise the same confirmation path as Return without opening selection windows.
@interface TCSelector (Tests)
- (void)setEditor:(TCEditor *)editor;
- (void)setArea:(NSRect)area;
- (void)confirm:(BOOL)button;
- (void)redraw;
- (BOOL)handleKey:(NSEvent *)event;
@end

@interface TCFailedSampleEditor : TCEditor
@end

@implementation TCFailedSampleEditor
// Fail only the source bitmap needed to resample a mosaic over edited text.
- (NSImage *)renderArea:(NSRect)area before:(TCMark *)stop {
    return stop ? nil : [super renderArea:area before:stop];
}
@end

// Give the selector a keyboard target without activating TiCap on the test host.
@interface TCTestApplication : NSApplication
@property(weak) NSWindow *focused;
@end

@implementation TCTestApplication
// Route synthetic Return and Escape events to the current field editor.
- (NSWindow *)keyWindow { return self.focused ?: [super keyWindow]; }
@end

@interface TCTestWindow : NSWindow
@end

@implementation TCTestWindow
// Match the borderless overlay's focus and unmodified display coordinates.
- (BOOL)canBecomeKeyWindow { return YES; }

// Keep the simulated desktop independent of the host's Dock and menu bar.
- (NSRect)constrainFrameRect:(NSRect)rect toScreen:(NSScreen *)screen { return rect; }

// Keep both synthetic displays hidden while the native field switches between them.
- (void)makeKeyWindow { ((TCTestApplication *)NSApp).focused = self; }

// Let AppKit start editing on the simulated key window.
- (BOOL)isKeyWindow { return ((TCTestApplication *)NSApp).focused == self; }
@end

// Normalize reverse cross-display drags, including fractional and offscreen endpoints.
static void testSelection(void) {
    NSRect bounds = NSMakeRect(-1600, -400, 3520, 1480);
    NSPoint a = NSMakePoint(-159.5, -89.5), b = NSMakePoint(320, 180);
    NSRect expected = NSMakeRect(-160, -90, 480, 270);
    CHECK(NSEqualRects(TCDragSelection(a, b, bounds), expected));
    CHECK(NSEqualRects(TCDragSelection(b, a, bounds), expected));
    CHECK(NSEqualRects(TCDragSelection(NSMakePoint(-1800, -500), b, bounds), NSMakeRect(-1600, -400, 1920, 580)));
    CHECK(NSIsEmptyRect(TCDragSelection(b, NSMakePoint(320, 30), bounds)));
    CHECK(NSIsEmptyRect(TCDragSelection(b, NSMakePoint(90, 180), bounds)));
    ToolbarRect crop = TCToolbarRect(NSMakeRect(-80, -60, 200, 100));
    ToolbarRect screen = TCToolbarRect(NSMakeRect(-160, -180, 480, 270));
    for (int i = 0; i < SELECTION_EDGE_COUNT; ++i) {
        int edge = selectionEdges[i];
        ToolbarPoint p = selectionHandle(crop, edge);
        CHECK(selectionEdgeAt(crop, p.x, p.y, EDGE_REACH) == edge);
        ToolbarRect r = resizeSelection(crop, edge, p, (ToolbarPoint){p.x + 12, p.y - 7}, screen);
        CHECK(r.left == (edge & EDGE_LEFT ? -68 : -80) && r.right == (edge & EDGE_RIGHT ? 132 : 120));
        CHECK(r.top == (edge & EDGE_TOP ? -47 : -40) && r.bottom == (edge & EDGE_BOTTOM ? 53 : 60));
    }
    CHECK(selectionEdgeAt(crop, 81, -41, EDGE_REACH) == EDGE_TOP);
    CHECK(!selectionEdgeAt(crop, 0, 0, EDGE_REACH));
    ToolbarRect r = resizeSelection(crop, EDGE_LEFT | EDGE_BOTTOM, (ToolbarPoint){-83, 60},
                                    (ToolbarPoint){-160, -90}, screen);
    CHECK(r.left == screen.left && r.bottom == crop.top + 1);
    r = resizeSelection(crop, EDGE_RIGHT | EDGE_BOTTOM, (ToolbarPoint){124, 62}, (ToolbarPoint){319, 179}, screen);
    CHECK(r.right == screen.right && r.bottom == screen.bottom);
    testFullscreenKeys();
}

// A Retina display affects only intersecting captures and never exceeds the encoder cap.
static void testRecordingSize(void) {
    TCDisplay *retina = [TCDisplay new];
    retina.frame = NSMakeRect(-1440, 0, 1440, 900);
    retina.scale = 2;
    CHECK(CGSizeEqualToSize(TCRecordingSize(@[], NSMakeRect(0, 0, 15, 100)), CGSizeZero));
    CHECK(CGSizeEqualToSize(TCRecordingSize(@[retina], NSMakeRect(0, 0, 17, 16)), CGSizeMake(16, 16)));
    CHECK(CGSizeEqualToSize(TCRecordingSize(@[retina], NSMakeRect(-10, 0, 101, 51)), CGSizeMake(202, 102)));
    CHECK(CGSizeEqualToSize(TCRecordingSize(@[], NSMakeRect(0, 0, 3840, 2160)), CGSizeMake(1920, 1080)));
    CHECK(CGSizeEqualToSize(TCRecordingSize(@[], NSMakeRect(0, 0, 1080, 1920)), CGSizeMake(606, 1080)));
    CHECK(CGSizeEqualToSize(TCRecordingSize(@[], NSMakeRect(0, 0, 3840, 30)), CGSizeZero));
}

// Sample the bitmap created by the editor without a window or display capture.
static NSUInteger green(NSImage *image, NSInteger x, NSInteger y) {
    NSBitmapImageRep *bitmap = (NSBitmapImageRep *)image.representations.firstObject;
    CHECK([bitmap isKindOfClass:NSBitmapImageRep.class]);
    NSUInteger pixel[4];
    [bitmap getPixel:pixel atX:x y:y];
    return pixel[1];
}

// Check the outline, the pixelated stripe and both stages of undo on a frozen image.
TCEditor *testEditor(BOOL copy) {
    TCDisplay *display = [TCDisplay new];
    display.frame = NSMakeRect(-36, 0, 72, 72);
    display.scale = 1;
    display.image = TCBitmap(display.frame.size, 1, ^{
        [NSColor.whiteColor setFill];
        NSRectFill(NSMakeRect(0, 0, 72, 72));
        [NSColor.blackColor setFill];
        NSRectFill(NSMakeRect(30, 0, 1, 72));
    });
    TCEditor *editor = [[TCEditor alloc] initWithArea:display.frame displays:@[display]];
    editor.changed = ^{};
    editor.brushChanged = ^(CGFloat size) {};
    __block int starts = 0;
    editor.action = ^(TCTool tool) { if (tool == TCScroll) ++starts; };
    [editor pressTool:TCScroll];
    CHECK(starts == 1 && editor.tool == TCScroll);
    [editor pressTool:TCRectangle];
    [editor mouseDown:NSMakePoint(28, 64) view:nil];
    [editor drag:NSMakePoint(-28, 8) shift:NO finished:YES];
    [editor pressTool:TCScroll];
    CHECK(starts == 1 && editor.tool == TCRectangle);
    CHECK(green(editor.image, 8, 36) < 200 && green(editor.image, 8, 12) < 200);
    CHECK(green(editor.image, 29, 36) == 255 && green(editor.image, 30, 36) == 0);
    [editor pressTool:TCEllipse];
    [editor mouseDown:NSMakePoint(-20, 56) view:nil];
    [editor drag:NSMakePoint(20, 16) shift:NO finished:YES];
    CHECK(green(editor.image, 16, 36) < 200 && green(editor.image, 16, 20) == 255);
    [editor undo];
    [editor pressTool:TCMosaic];
    [editor mouseDown:NSMakePoint(-6, 36) view:nil];
    NSImage *preview = TCBitmap(display.frame.size, 1, ^{ [editor drawInArea:display.frame window:nil]; });
    CHECK(green(preview, 30, 36) != 0 && green(preview, 30, 12) == 0);
    CHECK([editor escape] && editor.tool == TCMosaic);
    [editor drag:NSMakePoint(-6, 36) shift:NO finished:YES];
    CHECK(green(editor.image, 30, 36) == 0);
    [editor mouseDown:NSMakePoint(-6, 36) view:nil];
    [editor drag:NSMakePoint(-6, 36) shift:NO finished:YES];
    CHECK(green(editor.image, 30, 36) != 0);
    [editor undo];
    CHECK(green(editor.image, 30, 36) == 0);
    [editor mouseDown:NSMakePoint(-16, 36) view:nil];
    [editor drag:NSMakePoint(16, 36) shift:NO finished:YES];
    CHECK(green(editor.image, 29, 36) == green(editor.image, 30, 36));
    CHECK(green(editor.image, 30, 12) == 0 && green(display.image, 29, 36) != green(display.image, 30, 36));
    // The round end of the mosaic covers the outline at (8, 36).
    NSUInteger overlap = green(editor.image, 8, 36);
    NSUInteger masked = green(editor.image, 30, 36);
    [editor beginResize];
    [editor resizeTo:NSMakeRect(18, 0, 18, 72)];
    CHECK(NSEqualSizes(editor.image.size, NSMakeSize(18, 72)));
    [editor resizeTo:NSMakeRect(-20, 8, 48, 56)];
    CHECK(green(editor.image, 14, 28) == masked && green(editor.image, 13, 28) == masked);
    [editor resizeTo:display.frame];
    [editor mouseDown:NSMakePoint(-16, 18) view:nil];
    [editor drag:NSMakePoint(16, 18) shift:NO finished:YES];
    [editor undo];
    CHECK(green(editor.image, 8, 16) < 200);
    CHECK(green(editor.image, 8, 36) == overlap && green(editor.image, 30, 36) == masked);
    [editor pressTool:TCUndo];
    CHECK(green(editor.image, 8, 36) < 200);
    CHECK(green(editor.image, 29, 36) == 255 && green(editor.image, 30, 36) == 0);
    [editor undo];
    CHECK(green(editor.image, 8, 36) == 255);
    [editor pressTool:TCArrow];
    [editor mouseDown:NSMakePoint(28, 36) view:nil];
    [editor drag:NSMakePoint(-28, 43) shift:NO finished:NO];
    [editor drag:NSMakePoint(-28, 43) shift:YES finished:NO];
    preview = TCBitmap(display.frame.size, 1, ^{ [editor drawInArea:display.frame window:nil]; });
    CHECK(green(preview, 12, 36) < 200);
    [editor drag:NSMakePoint(-28, 43) shift:YES finished:YES];
    CHECK(green(editor.image, 12, 36) < 200);
    CHECK(green(editor.image, 18, 39) < 200 && green(editor.image, 50, 39) == 255);
    [editor mouseDown:NSMakePoint(-28, 8) view:nil];
    [editor drag:NSMakePoint(28, 64) shift:NO finished:NO];
    CHECK([editor escape] && editor.tool == TCArrow);
    [editor drag:NSMakePoint(28, 64) shift:NO finished:YES];
    CHECK(![editor escape] && green(editor.image, 18, 39) < 200);
    [editor undo];
    CHECK(green(editor.image, 18, 39) == 255);

    // Return while the mouse is still down must include the entire visible mask.
    [editor pressTool:TCMosaic];
    [editor mouseDown:NSMakePoint(-16, 36) view:nil];
    [editor drag:NSMakePoint(16, 36) shift:NO finished:NO];
    [editor undo];
    TCSelector *selector = [TCSelector new];
    [selector setEditor:editor];
    [selector setArea:display.frame];
    __block NSImage *copied = nil;
    __block int calls = 0;
    selector.completed = ^(NSImage *image, NSRect area, NSError *error) {
        CHECK(!error && ++calls == 1);
        if (copy)
            CHECK(NSEqualRects(area, display.frame));
        copied = image;
    };
    if (copy)
        [selector confirm:NO];
    else
        [selector cancel];
    CHECK(calls == 1);
    if (!copy) {
        CHECK(!copied);
        return editor;
    }
    CHECK(copied && green(copied, 29, 36) == green(copied, 30, 36));
    CHECK(green(copied, 30, 12) == 0);
    return editor;
}

// Send a keyboard event through the same handler as the overlay's local event monitor.
BOOL sendKey(TCSelector *selector, unsigned short code, NSEventModifierFlags flags, BOOL repeat) {
    NSString *key = code == 53 ? @"\033" : @"\r";
    return [selector handleKey:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
        modifierFlags:flags timestamp:0 windowNumber:0 context:nil characters:key
        charactersIgnoringModifiers:key isARepeat:repeat keyCode:code]];
}

// Collect the colored pixels in the strip covered by the mosaic.
static NSUInteger tint(NSImage *image) {
    NSUInteger sum = 0;
    for (NSInteger y = 84; y < 96; ++y)
        for (NSInteger x = 16; x < 138; ++x)
            sum += 255 - green(image, x, y);
    return sum;
}

// Exercise real text controls, selection keys, cross-display dragging and revision history.
static void testText(void) {
    NSMutableArray<NSWindow *> *windows = [NSMutableArray array];
    TCDisplay *display = [TCDisplay new];
    display.frame = NSMakeRect(0, 0, 640, 180);
    display.scale = 1;
    display.image = TCBitmap(display.frame.size, 1, ^{
        [NSColor.whiteColor setFill];
        NSRectFill(NSMakeRect(0, 0, 640, 180));
    });
    for (int i = 0; i < 2; ++i) {
        TCTestWindow *window = [[TCTestWindow alloc] initWithContentRect:NSMakeRect(i * 320, 0, 320, 180)
            styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        window.releasedWhenClosed = NO;
        [windows addObject:window];
    }
    TCEditor *editor = [[TCEditor alloc] initWithArea:display.frame displays:@[display]];
    editor.changed = ^{};
    editor.brushChanged = ^(CGFloat size) {};
    editor.overlays = windows;
    TCScreenshotTools *tools = [editor valueForKey:@"tools"];
    NSButton *undo = [NSButton new];
    undo.enabled = NO;
    [tools setValue:undo forKey:@"undo"];
    TCSelector *selector = [TCSelector new];
    [selector setEditor:editor];
    [selector setArea:display.frame];
    NSView *left = windows.firstObject.contentView, *right = windows.lastObject.contentView;
    NSPoint point = NSMakePoint(20, 90), hit = NSMakePoint(30, 90);
    [editor pressTool:TCText];
    [editor mouseDown:point view:left];
    CHECK(undo.enabled && NSWidth(editor.field.frame) >= 5 * editor.field.font.pointSize);
    [editor pressTool:TCUndo];
    CHECK(!editor.field && !undo.enabled);
    [editor mouseDown:point view:left];
    NSTextView *input = (NSTextView *)editor.field.currentEditor;
    CHECK(input && NSApp.keyWindow.firstResponder == input);
    NSEventModifierFlags modifiers[] = {0, NSEventModifierFlagOption, NSEventModifierFlagControl, NSEventModifierFlagShift};
    for (int i = 0; i < 4; ++i) {
        CHECK(sendKey(selector, 36, modifiers[i], NO));
        CHECK(input.string.length == (NSUInteger)i + 1);
    }
    [input setMarkedText:@"拼" selectedRange:NSMakeRange(1, 0) replacementRange:NSMakeRange(0, input.string.length)];
    CHECK(input.hasMarkedText && !sendKey(selector, 53, 0, NO) && editor.field);
    [input unmarkText];
    input.string = @"TiCap\n你好";
    [editor controlTextDidChange:nil];
    [editor mouseDown:NSMakePoint(200, 140) view:left];
    CHECK(!editor.field.stringValue.length);
    [tools setTextColor:NSColor.systemBlueColor size:15];
    [editor toolOptionsChanged];
    editor.field.currentEditor.string = @"Second";
    [editor mouseDown:hit view:left];
    CHECK([editor.field.stringValue isEqual:@"TiCap\n你好"]);
    CHECK(tools.font == 22 && [tools.color isEqual:NSColor.systemRedColor]);
    editor.field.currentEditor.string = @"Revised";
    [editor controlTextDidChange:nil];
    CHECK(sendKey(selector, 53, 0, NO) && !editor.field && editor.tool == TCNone);
    CHECK(sendKey(selector, 53, 0, YES) && undo.enabled);
    [editor pressTool:TCText];
    [editor mouseDown:hit view:left];
    CHECK([editor.field.stringValue isEqual:@"Revised"]);
    [editor deleteText:editor.removeButton];
    [editor mouseDown:hit view:left];
    CHECK(!editor.field.stringValue.length);
    [editor finishText];
    [editor undo];
    [editor mouseDown:hit view:left];
    CHECK([editor.field.stringValue isEqual:@"Revised"]);
    [editor finishText];
    [editor undo];
    [editor mouseDown:hit view:left];
    CHECK([editor.field.stringValue isEqual:@"TiCap\n你好"]);

    NSRect box = editor.field.frame;
    NSPoint edge = NSMakePoint(NSMinX(box) + 1, NSMidY(box));
    NSPoint moved = NSMakePoint(edge.x + 340, edge.y);
    [editor mouseDown:edge view:left];
    [editor drag:moved shift:NO finished:NO];
    CHECK([editor escape] && NSEqualRects(box, editor.field.frame));
    [editor mouseDown:edge view:left];
    [editor drag:moved shift:NO finished:YES];
    CHECK(editor.field.window == right.window && [editor.field.stringValue isEqual:@"TiCap\n你好"]);
    [editor finishText];
    [editor mouseDown:moved view:right];
    [editor drag:NSMakePoint(-10, -10) shift:NO finished:YES];
    CHECK(!editor.field);
    [editor mouseDown:NSMakePoint(10, 12) view:left];
    CHECK([editor.field.stringValue isEqual:@"TiCap\n你好"] && NSMinX(editor.field.frame) == 0);
    [editor finishText];
    [editor undo];
    [editor mouseDown:NSMakePoint(370, 90) view:right];
    CHECK([editor.field.stringValue isEqual:@"TiCap\n你好"]);
    [editor finishText];
    [editor undo];
    [editor mouseDown:hit view:left];
    CHECK([editor.field.stringValue isEqual:@"TiCap\n你好"]);

    // Replaying the mask must follow the underlying text, even after a crop change.
    editor.field.currentEditor.string = @"MMMMMM";
    [editor controlTextDidChange:nil];
    [editor pressTool:TCMosaic];
    [editor mouseDown:NSMakePoint(12, 90) view:left];
    [editor drag:NSMakePoint(145, 90) shift:NO finished:YES];
    NSUInteger masked = tint(editor.image);
    CHECK(masked > 0);
    [editor beginResize];
    [editor resizeTo:NSMakeRect(0, 0, 320, 180)];
    [editor pressTool:TCText];
    [editor mouseDown:hit view:left];
    [editor deleteText:editor.removeButton];
    [editor resizeTo:display.frame];
    CHECK(tint(editor.image) == 0);
    [editor undo];
    CHECK(tint(editor.image) == masked);
    [editor mouseDown:NSMakePoint(210, 140) view:left];
    CHECK([editor.field.stringValue isEqual:@"Second"] && tools.font == 15);
    __block NSImage *copied = nil;
    selector.completed = ^(NSImage *image, NSRect area, NSError *error) {
        CHECK(!error);
        copied = image;
    };
    [selector confirm:YES];
    CHECK(copied && !editor.field && !editor.removeButton && tint(copied) == masked);

    // A failed grid rebuild must close the selection without publishing a partial image.
    TCEditor *failed = [[TCFailedSampleEditor alloc] initWithArea:display.frame displays:@[display]];
    TCSelector *selection = [TCSelector new];
    [selection setEditor:failed];
    [selection setArea:display.frame];
    __weak TCSelector *weakSelection = selection;
    failed.changed = ^{ [weakSelection redraw]; };
    failed.brushChanged = ^(CGFloat size) {};
    failed.overlays = windows;
    __block int errors = 0;
    selection.completed = ^(NSImage *image, NSRect area, NSError *error) {
        CHECK(!image && error);
        ++errors;
    };
    [failed pressTool:TCText];
    [failed mouseDown:point view:left];
    failed.field.currentEditor.string = @"Private";
    [failed pressTool:TCMosaic];
    [failed mouseDown:point view:left];
    [failed drag:hit shift:NO finished:YES];
    CHECK(failed.image && !errors);
    [failed pressTool:TCText];
    [failed mouseDown:hit view:left];
    [selection confirm:YES];
    CHECK(!failed.image && errors == 1);
    for (NSWindow *window in windows)
        [window close];
}

// Inspect cleanup candidates in an isolated directory without actually using the Trash.
static void testRecordingCleanup(void) {
    NSFileManager *files = NSFileManager.defaultManager;
    NSURL *folder = [files.temporaryDirectory URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
    CHECK([files createDirectoryAtURL:folder withIntermediateDirectories:NO attributes:nil error:NULL]);
    NSDate *cutoff = [NSDate dateWithTimeIntervalSince1970:1700000000];
    NSDate *old = [cutoff dateByAddingTimeInterval:-1];
    NSArray *names = @[@"TiCap-20230101-010203-004.mp4", @"TiCap-20230101-010203-005.mp4",
                       @"TiCap-20230101-010203-00x.mp4", @"TiCap-20230101-010203-006.mp4.bak", @"family.mp4",
                       @"TiCap-20230101-010203.mp4"];
    for (NSString *name in names) {
        NSURL *file = [folder URLByAppendingPathComponent:name];
        NSDate *date = [name isEqual:names[1]] ? cutoff : old;
        CHECK([files createFileAtPath:file.path contents:nil attributes:nil]);
        CHECK([files setAttributes:@{NSFileModificationDate:date} ofItemAtPath:file.path error:NULL]);
    }
    NSURL *readOnly = [folder URLByAppendingPathComponent:@"TiCap-20230101-010203-006.mp4"];
    NSDictionary *attributes = @{NSFilePosixPermissions:@0444, NSFileModificationDate:old};
    CHECK([files createFileAtPath:readOnly.path contents:nil attributes:attributes]);
    NSURL *link = [folder URLByAppendingPathComponent:@"TiCap-20230101-010203-007.mp4"];
    CHECK([files createSymbolicLinkAtURL:link withDestinationURL:[folder URLByAppendingPathComponent:names[0]] error:NULL]);
    NSURL *nested = [folder URLByAppendingPathComponent:@"TiCap-20230101-010203-008.mp4" isDirectory:YES];
    CHECK([files createDirectoryAtURL:nested withIntermediateDirectories:NO attributes:nil error:NULL]);
    CHECK([files createFileAtPath:[nested URLByAppendingPathComponent:names[0]].path contents:nil
        attributes:@{NSFileModificationDate:old}]);
    CHECK([files setAttributes:@{NSFileModificationDate:old} ofItemAtPath:nested.path error:NULL]);
    NSArray<NSURL *> *expired = TCExpiredRecordings(folder, cutoff);
    CHECK(expired.count == 1 && [expired.firstObject.lastPathComponent isEqual:names[0]]);
    CHECK(!TCExpiredRecordings(folder, old).count);
    NSURL *first = TCRecordingURL(folder, old, NULL);
    CHECK(first && [files createFileAtPath:first.path contents:nil attributes:nil]);
    NSURL *second = TCRecordingURL(folder, old, NULL);
    CHECK(second && ![second isEqual:first] && [files createFileAtPath:second.path contents:nil attributes:nil]);
    CHECK([files setAttributes:@{NSFileModificationDate:old} ofItemAtPath:second.path error:NULL]);
    CHECK([[TCExpiredRecordings(folder, cutoff) valueForKey:@"lastPathComponent"] containsObject:second.lastPathComponent]);
    NSURL *alias = [nested URLByAppendingPathComponent:@"link"];
    CHECK([files createSymbolicLinkAtURL:alias withDestinationURL:folder error:NULL]);
    CHECK(!TCExpiredRecordings(alias, cutoff).count);
    CHECK([files removeItemAtURL:folder error:NULL]);
}

// Stop the real writer before its first frame, with no screen streams or permissions.
static void testRecordingStop(void) {
    NSFileManager *files = NSFileManager.defaultManager;
    NSURL *folder = [files.temporaryDirectory URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
    CHECK([files createDirectoryAtURL:folder withIntermediateDirectories:NO attributes:nil error:NULL]);
    NSURL *output = [folder URLByAppendingPathComponent:@"test.mp4"];
    CHECK([files createFileAtPath:output.path contents:nil attributes:nil]);
    TCDiscardIncompleteRecording(output, NO);
    CHECK(![files fileExistsAtPath:output.path]);
    CHECK([files createFileAtPath:output.path contents:[NSData dataWithBytes:"x" length:1] attributes:nil]);
    TCDiscardIncompleteRecording(output, NO);
    CHECK([files attributesOfItemAtPath:output.path error:NULL].fileSize == 1);
    TCDiscardIncompleteRecording(output, YES);
    CHECK(![files fileExistsAtPath:output.path]);
    enum { cancelled, interrupted, tooSmall };
    for (int scenario = cancelled; scenario <= tooSmall; ++scenario) {
        TCRecorder *recorder = [TCRecorder new];
        NSError *interruption = TCError(@"Stream interrupted");
        __block BOOL started = NO, done = NO;
        recorder.started = ^{ started = YES; };
        recorder.finished = ^(NSURL *file, NSError *error) {
            CHECK(!started && !done && !file);
            if (scenario == cancelled) CHECK(!error);
            if (scenario == interrupted) CHECK(error == interruption);
            if (scenario == tooSmall) CHECK(error);
            done = YES;
        };
        [recorder start:@[] area:NSMakeRect(0, 0, scenario == tooSmall ? 15 : 64, 64) folder:folder audio:NO];
        if (scenario == interrupted)
            [recorder stream:testStream() didStopWithError:interruption];
        [recorder stop];
        CHECK(recorder.stopping);
        while (!done)
            [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
        NSArray *outputs = [files contentsOfDirectoryAtPath:folder.path error:NULL];
        CHECK(outputs && !outputs.count);
    }
    CHECK([files removeItemAtURL:folder error:NULL]);
}

// Exercise AppKit's upward Y axis, both row orders and each screen-edge fallback.
static void testTooltip(void) {
    NSRect work = NSMakeRect(-1600, -400, 1600, 900), row = NSMakeRect(-400, 0, 220, 38);
    NSRect other = NSMakeRect(-500, 44, 320, 38), button = NSMakeRect(-370, 5, 28, 28);
    NSSize size = NSMakeSize(80, 24);
    CHECK(NSEqualPoints(TCTipOrigin(work, row, NSZeroRect, button, size), NSMakePoint(-396, 44)));
    CHECK(NSEqualPoints(TCTipOrigin(work, row, other, button, size), NSMakePoint(-396, 88)));
    CHECK(NSEqualPoints(TCTipOrigin(work, other, row, NSMakeRect(-470, 49, 28, 28), size), NSMakePoint(-496, 88)));
    row = NSMakeRect(-1600, 0, 220, 38);
    button = NSMakeRect(-1594, 5, 16, 28);
    CHECK(NSEqualPoints(TCTipOrigin(work, row, NSZeroRect, button, size), NSMakePoint(-1600, 44)));
    row = NSMakeRect(-1560, 462, 220, 38);
    CHECK(NSEqualPoints(TCTipOrigin(work, row, NSZeroRect, NSOffsetRect(button, 40, 462), size), NSMakePoint(-1334, 469)));
    row = NSMakeRect(-240, 462, 220, 38);
    CHECK(NSEqualPoints(TCTipOrigin(work, row, NSZeroRect, NSOffsetRect(button, 1360, 462), size), NSMakePoint(-326, 469)));
    work = NSMakeRect(0, 0, 300, 600);
    row = NSMakeRect(40, 562, 220, 38);
    other = NSMakeRect(20, 518, 240, 38);
    CHECK(NSEqualPoints(TCTipOrigin(work, row, other, NSMakeRect(70, 567, 28, 28), size), NSMakePoint(44, 488)));
}

// Run each suite in its own CTest process.
int main(int argc, char **argv) {
    @autoreleasepool {
        CHECK(argc == 2);
        if (!strcmp(argv[1], "selection") || !strcmp(argv[1], "editor") || !strcmp(argv[1], "clipboard") ||
            !strcmp(argv[1], "scrolling_leak"))
            [TCTestApplication sharedApplication];
        if (!strcmp(argv[1], "selection")) testSelection();
        else if (!strcmp(argv[1], "recording_size")) testRecordingSize();
        else if (!strcmp(argv[1], "editor")) {
            testEditor(YES);
            testText();
            testScrolling(YES, NO);
        } else if (!strcmp(argv[1], "recording_stop")) testRecordingStop();
        else if (!strcmp(argv[1], "recording_cleanup")) testRecordingCleanup();
        else if (!strcmp(argv[1], "tooltip")) testTooltip();
        else if (!strcmp(argv[1], "clipboard")) testClipboard();
        else if (!strcmp(argv[1], "recording_output")) testRecordingOutput(NO);
        else if (!strcmp(argv[1], "recording_interrupt")) testRecordingOutput(YES);
        else if (!strcmp(argv[1], "screenshot_leak") || !strcmp(argv[1], "scrolling_leak") ||
                 !strcmp(argv[1], "recording_leak")) testLeaks(argv[1]);
        else return EXIT_FAILURE;
    }
    return 0;
}
