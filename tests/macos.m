#import "TiCap.h"
#include "check.h"

// Select the editor's active tool without opening its floating panels.
@interface TCEditor (Tests)
- (void)setTool:(TCTool)tool;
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
}

// A Retina display affects only intersecting captures and never exceeds the encoder cap.
static void testRecordingSize(void) {
    TCDisplay *retina = [TCDisplay new];
    retina.frame = NSMakeRect(-1440, 0, 1440, 900);
    retina.scale = 2;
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
static void testEditor(void) {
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
    [editor setTool:TCShape];
    [editor mouseDown:NSMakePoint(28, 64) view:nil];
    [editor drag:NSMakePoint(-28, 8) shift:NO finished:YES];
    CHECK(green(editor.image, 8, 36) < 200);
    CHECK(green(editor.image, 29, 36) == 255 && green(editor.image, 30, 36) == 0);
    [editor setTool:TCMosaic];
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
    CHECK(green(editor.image, 8, 16) < 200);
    CHECK(green(editor.image, 8, 36) == overlap && green(editor.image, 30, 36) == masked);
    [editor undo];
    CHECK(green(editor.image, 8, 36) < 200);
    CHECK(green(editor.image, 29, 36) == 255 && green(editor.image, 30, 36) == 0);
    [editor undo];
    CHECK(green(editor.image, 8, 36) == 255);
    [editor setTool:TCArrow];
    [editor mouseDown:NSMakePoint(28, 36) view:nil];
    [editor drag:NSMakePoint(-28, 43) shift:YES finished:YES];
    CHECK(green(editor.image, 12, 36) < 200);
    CHECK(green(editor.image, 18, 39) < 200 && green(editor.image, 50, 39) == 255);
    [editor mouseDown:NSMakePoint(-28, 8) view:nil];
    [editor drag:NSMakePoint(28, 64) shift:NO finished:NO];
    CHECK([editor escape] && editor.tool == TCArrow);
    [editor drag:NSMakePoint(28, 64) shift:NO finished:YES];
    CHECK([editor escape] && editor.tool == TCNone);
    CHECK(![editor escape] && green(editor.image, 18, 39) < 200);
    [editor undo];
    CHECK(green(editor.image, 18, 39) == 255);
}

// Stop the real writer before its first frame, with no screen streams or permissions.
static void testRecordingStop(void) {
    NSFileManager *files = NSFileManager.defaultManager;
    NSURL *folder = [files.temporaryDirectory URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
    CHECK([files createDirectoryAtURL:folder withIntermediateDirectories:NO attributes:nil error:NULL]);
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
        [recorder start:@[] area:NSMakeRect(0, 0, scenario == tooSmall ? 15 : 64, 64) folder:folder];
        if (scenario == interrupted) {
            SCStream *stream = nil;
            [recorder stream:stream didStopWithError:interruption];
        }
        [recorder stop];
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
        if (!strcmp(argv[1], "selection")) testSelection();
        else if (!strcmp(argv[1], "recording_size")) testRecordingSize();
        else if (!strcmp(argv[1], "editor")) testEditor();
        else if (!strcmp(argv[1], "recording_stop")) testRecordingStop();
        else if (!strcmp(argv[1], "tooltip")) testTooltip();
        else return EXIT_FAILURE;
    }
    return 0;
}
