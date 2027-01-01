#import "capture/Desktop.h"
#import "capture/Editor.h"
#import "capture/Scrolling.h"
#import "capture/Selector.h"
#import "ui/Controls.h"
#import "ui/Toolbar.h"
#import <QuartzCore/QuartzCore.h>
#include "check.h"
#include "scroll_page.h"

BOOL sendKey(TCSelector *selector, unsigned short code, NSEventModifierFlags flags, BOOL repeat);
static TCDisplay *pointerDisplay;
static const NSRect desktop = {{-160, 0}, {320, 120}};

@interface TCHiddenEditor : TCEditor
@end

@implementation TCHiddenEditor
// Keep the floating panel off the test host's desktop.
- (void)showTools {}
@end

#define TCEditor TCHiddenEditor
#define TCScreenAt(point) pointerDisplay
#define TCDesktopBounds() desktop
#import "capture/Selector.m"
#undef TCDesktopBounds
#undef TCScreenAt
#undef TCEditor

// Return selects the pointer's display and Option-Return selects both displays.
void testFullscreenKeys(void) {
    pointerDisplay = [TCDisplay new];
    TCDisplay *right = [TCDisplay new];
    pointerDisplay.frame = NSMakeRect(-160, 0, 160, 120);
    right.frame = NSMakeRect(0, 0, 160, 120);
    pointerDisplay.scale = right.scale = 1;
    pointerDisplay.image = right.image = TCBitmap(right.frame.size, 1, ^{
        [NSColor.whiteColor setFill];
        NSRectFill(right.frame);
    });
    for (int i = 0; i < 4; ++i) {
        TCSelector *selector = [TCSelector new];
        selector.displays = @[pointerDisplay, right];
        selector.recording = i >= 2;
        NSEventModifierFlags flags = i & 1 ? NSEventModifierFlagOption : 0;
        NSRect expected = flags ? desktop : pointerDisplay.frame;
        __block int starts = 0, completions = 0;
        selector.selected = ^(NSRect area, BOOL region) {
            CHECK(!region && NSEqualRects(area, expected));
            ++starts;
        };
        selector.completed = ^(NSImage *image, NSRect area, NSError *error) {
            CHECK(!image && !error);
            ++completions;
        };
        CHECK(sendKey(selector, 36, flags, NO));
        CHECK(!completions);
        if (selector.recording) {
            CHECK(starts == 1 && !selector.editor);
        } else {
            TCEditor *editor = selector.editor;
            CHECK(!starts && editor && NSEqualRects(editor.area, expected));
            CHECK(sendKey(selector, 36, flags, YES));
            CHECK(!completions && selector.editor == editor);
            [selector cancel];
            CHECK(completions == 1);
        }
    }
    pointerDisplay = nil;
}

static NSPasteboard *board;

@interface NSPasteboard (TiCapTests)
+ (NSPasteboard *)testPasteboard;
@end

@implementation NSPasteboard (TiCapTests)
// Route the production write to an isolated system pasteboard.
+ (NSPasteboard *)testPasteboard { return board; }
@end

#define generalPasteboard testPasteboard
#import "ui/Controls.m"
#undef generalPasteboard

@interface TCTestControls : TCControls
@end

@implementation TCTestControls
// Suppress the toast while retaining the normal publication path.
- (void)notice:(NSString *)text area:(NSRect)area {}
@end

// Read native images and file URLs back and preserve the board on cancel or opt-out.
void testClipboard(void) {
    board = [NSPasteboard pasteboardWithUniqueName];
    TCControls *controls = [TCTestControls new];
    NSRect area = NSMakeRect(0, 0, 32, 16);
    NSImage *image = TCBitmap(area.size, 1, ^{
        [NSColor.redColor setFill];
        NSRectFill(area);
    });
    [controls publishScreenshot:image area:area];
    NSArray<NSImage *> *images = [board readObjectsForClasses:@[NSImage.class] options:nil];
    CHECK(images.count == 1 && NSEqualSizes(images.firstObject.size, area.size));
    NSBitmapImageRep *rep = [NSBitmapImageRep imageRepWithData:images.firstObject.TIFFRepresentation];
    NSColor *pixel = [rep colorAtX:1 y:1];
    CHECK(pixel.redComponent > 0.9 && pixel.greenComponent < 0.1 && pixel.blueComponent < 0.1);
    NSURL *file = [NSURL fileURLWithPath:@"/tmp/TiCap Test/录屏.mp4"];
    [controls publishMovie:file area:area copy:YES displayChanged:NO];
    NSArray *urls = [board readObjectsForClasses:@[NSURL.class] options:nil];
    CHECK(urls.count == 1 && [urls.firstObject isEqual:file]);
    NSInteger change = board.changeCount;
    [controls publishMovie:nil area:area copy:YES displayChanged:NO];
    [controls publishMovie:file area:area copy:NO displayChanged:NO];
    CHECK(board.changeCount == change);
    [board releaseGlobally];
    board = nil;
}

@interface TCScrolling (Tests)
- (void)receiveFrame:(CGImageRef)frame;
@end

@interface TCTestScrolling : TCScrolling
@property BOOL away;
@property int offset, previews;
@end

@implementation TCTestScrolling
// Simulate leaving the original window without switching foreground applications.
- (BOOL)checkTarget { return !self.away; }

// Avoid placing a preview panel over the user's windows.
- (void)createPreview {}

// Count accepted viewports without opening a panel.
- (void)updatePreview { ++_previews; }

// Supply the selected viewport without requesting screen recording permission.
- (void)readFrame {
    uint32_t page[PAGE_WIDTH * (VIEW_HEIGHT + SCROLL_STEP)];
    fillScrollPage(page);
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef dc = CGBitmapContextCreate(page + _offset * PAGE_WIDTH, PAGE_WIDTH, VIEW_HEIGHT, 8,
        PAGE_WIDTH * 4, space, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
    CHECK(dc);
    CGImageRef frame = CGBitmapContextCreateImage(dc);
    [self receiveFrame:frame];
    CGImageRelease(frame);
    CGContextRelease(dc);
    CGColorSpaceRelease(space);
}
@end

// Resume on the original window, then discard or copy the last usable stitched image.
TCScrolling *testScrolling(BOOL copy, BOOL interrupt) {
    TCTestScrolling *session = [TCTestScrolling new];
    TCDisplay *display = [TCDisplay new];
    display.frame = NSMakeRect(0, 0, PAGE_WIDTH, VIEW_HEIGHT);
    display.scale = 1;
    TCScreenshotTools *tools = [TCScreenshotTools new];
    __block int completions = 0;
    session.completed = ^(NSImage *image, NSError *error) {
        CHECK(!error && !completions);
        if (copy)
            CHECK(image && NSEqualSizes(image.size, NSMakeSize(PAGE_WIDTH, VIEW_HEIGHT + SCROLL_STEP)));
        else
            CHECK(!image);
        ++completions;
    };
    [session start:display area:display.frame border:nil tools:tools];
    NSTimer *timer = [session valueForKey:@"timer"];
    CHECK(timer.valid && session.previews == 1);
    session.offset = SCROLL_STEP;
    session.away = YES;
    [session readFrame];
    CHECK(session.previews == 1);
    session.away = NO;
    [session readFrame];
    CHECK(session.previews == 2 && !completions);
    if (interrupt) {
        [session receiveFrame:NULL];
        CHECK(!timer.valid && !completions);
    }
    tools.scrollAction(copy ? TCCopy : TCCancel);
    CHECK(completions == 1);
    [session close];
    CHECK(!timer.valid);
    return session;
}
