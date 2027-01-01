#import "Scrolling.h"
#import "Desktop.h"
#import "TiCap.h"
#import "ui/Toolbar.h"
#import "ui/ScreenshotTools.h"
#import <QuartzCore/QuartzCore.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#include "../../common/stitching.h"

// Match the shared, top-down BGRA frame layout at the display's physical resolution.
static CGContextRef bitmapContext(int width, int height) {
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef dc = CGBitmapContextCreate(NULL, width, height, 8, width * 4, space,
                                            kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(space);
    return dc;
}

@implementation TCScrolling {
    ScrollImage _image;
    TCDisplay *_display;
    SCStreamConfiguration *_config;
    CGContextRef _frame;
    NSRect _area;
    CGPoint _center;
    CGRect _targetFrame;
    pid_t _pid;
    CGWindowID _target;
    NSWindow *_border;
    TCScreenshotTools *_tools;
    TCBarPanel *_card;
    NSTextField *_status, *_size;
    NSImageView *_thumbnail;
    NSView *_viewport;
    NSTimer *_timer;
    BOOL _finishing, _reading;
}

// Locate the topmost application window under the same point before accepting each frame.
- (BOOL)checkTarget {
    NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
        kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
    for (NSDictionary *window in windows) {
        pid_t pid = [window[(__bridge NSString *)kCGWindowOwnerPID] intValue];
        CGRect bounds;
        if (pid == NSProcessInfo.processInfo.processIdentifier ||
            !CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)window[(__bridge NSString *)kCGWindowBounds],
                                                     &bounds) || !CGRectContainsPoint(bounds, _center))
            continue;
        CGWindowID number = [window[(__bridge NSString *)kCGWindowNumber] unsignedIntValue];
        if (!_target) {
            _pid = pid;
            _target = number;
            _targetFrame = bounds;
        }
        return pid == _pid && number == _target && CGRectEqualToRect(_targetFrame, bounds);
    }
    return NO;
}

// Render directly into a small thumbnail or a full-resolution clipboard image.
- (NSImage *)renderWidth:(int)w height:(int)h scale:(CGFloat)scale {
    CGContextRef dc = bitmapContext(w, h);
    if (!dc)
        return nil;
    scrollRender(&_image, CGBitmapContextGetData(dc), w, h);
    CGImageRef pixels = CGBitmapContextCreateImage(dc);
    CGContextRelease(dc);
    if (!pixels)
        return nil;
    NSImage *image = [[NSImage alloc] initWithCGImage:pixels size:NSMakeSize(w / scale, h / scale)];
    CGImageRelease(pixels);
    return image;
}

// Grow the card alongside the selection and shrink the image once it reaches the screen edge.
- (void)updatePreview {
    NSRect work = TCCaptureScreen(_area).visibleFrame, bar = _tools.scrollBounds;
    CGFloat x = NSMaxX(_area) + 10, bottom = NSMinY(work) + 10, top = NSMaxY(work) - 10;
    if (x + 164 > NSMaxX(work))
        x = NSMinX(_area) - 174 >= NSMinX(work) ? NSMinX(_area) - 174 : NSMaxX(work) - 174;
    if (x < NSMaxX(bar) && x + 164 > NSMinX(bar)) {
        if (top - NSMaxY(bar) > NSMinY(bar) - bottom)
            bottom = NSMaxY(bar) + 10;
        else
            top = NSMinY(bar) - 10;
    }
    CGFloat scale = _display.scale;
    CGFloat fit = MIN(1, MIN(152 * scale / _image.columns, MIN(560, top - bottom - 48) * scale / _image.rows));
    int w = MAX(1, (int)(_image.columns * fit)), h = MAX(1, (int)(_image.rows * fit));
    CGFloat width = w / scale, height = h / scale;
    CGFloat y = MAX(bottom, MIN(NSMaxY(_area), top) - height - 48);
    [_card setFrame:NSMakeRect(x, y, 164, height + 48) display:NO];
    _thumbnail.frame = NSMakeRect((164 - width) / 2, 42, width, height);
    _thumbnail.image = [self renderWidth:w height:h scale:scale];
    CGFloat vw = MIN(width, MAX(2, width * _image.width / _image.columns));
    CGFloat vh = MIN(height, MAX(2, height * _image.height / _image.rows));
    CGFloat vx = _image.direction == SCROLL_RIGHT ? NSMaxX(_thumbnail.frame) - vw : NSMinX(_thumbnail.frame);
    CGFloat vy = _image.direction == SCROLL_UP ? NSMaxY(_thumbnail.frame) - vh : NSMinY(_thumbnail.frame);
    _viewport.frame = NSMakeRect(vx, vy, vw, vh);
    _size.stringValue = [NSString stringWithFormat:@"%d × %d", _image.columns, _image.rows];
    [_card orderFrontRegardless];
}

// Display capture guidance below the preview.
- (void)showStatus:(NSString *)text {
    _status.stringValue = text;
    _status.textColor = TCColor(_timer ? BAR_MINT : BAR_MUTED);
}

// Present only a thumbnail and status beside the existing screenshot tool rows.
- (void)createPreview {
    _card = TCBar(NSMakeSize(164, 100), NO);
    _card.level = NSScreenSaverWindowLevel + 1;
    _card.ignoresMouseEvents = YES;
    _status = [NSTextField labelWithString:@""];
    _status.frame = NSMakeRect(3, 4, 158, 17);
    _status.alignment = NSTextAlignmentCenter;
    _status.lineBreakMode = NSLineBreakByTruncatingTail;
    _thumbnail = [NSImageView new];
    _viewport = [NSView new];
    _viewport.wantsLayer = YES;
    _viewport.layer.borderWidth = 1;
    _viewport.layer.borderColor = TCColor(BAR_MINT).CGColor;
    _size = [NSTextField labelWithString:@""];
    _size.frame = NSMakeRect(0, 22, 164, 17);
    _size.alignment = NSTextAlignmentCenter;
    _size.textColor = TCColor(BAR_TEXT);
    _size.font = [NSFont monospacedDigitSystemFontOfSize:12 weight:NSFontWeightMedium];
    [_card.contentView addSubview:_thumbnail];
    [_card.contentView addSubview:_viewport];
    [_card.contentView addSubview:_size];
    [_card.contentView addSubview:_status];
}

// Return only the last confirmed image and leave publishing to the normal screenshot path.
- (void)publish {
    NSImage *image = [self renderWidth:_image.columns height:_image.rows scale:_display.scale];
    self.completed(image, image ? nil : TCError(UI(MAC_SCROLL_RENDER_FAILED)));
}

// Keep the last usable image available when the capture cannot continue.
- (void)interrupt:(NSString *)reason {
    [_timer invalidate];
    _timer = nil;
    [self showStatus:reason];
    if (_finishing)
        [self publish];
}

// Follow the user's gesture and keep the last good seam until the content overlaps again.
- (void)appendManualFrame:(const uint32_t *)pixels {
    if (!scrollStable(&_image, pixels)) {
        int result = scrollAppend(&_image, pixels);
        if (result == SCROLL_ADDED || result == SCROLL_STILL) {
            if (result == SCROLL_ADDED)
                [self updatePreview];
            NSArray *hints = @[UI(SCROLL_IN_SELECTION), UI(SCROLL_DOWN),
                UI(SCROLL_UP), UI(SCROLL_RIGHT), UI(SCROLL_LEFT)];
            [self showStatus:hints[_image.direction]];
        } else if (result == SCROLL_UNCLEAR) {
            [self showStatus:UI(SCROLL_BACK)];
        } else {
            NSString *message = result == SCROLL_LIMIT ? UI(SCROLL_SIZE_LIMIT) : UI(OUT_OF_MEMORY);
            if (_image.rows)
                [self interrupt:message];
            else
                self.completed(nil, TCError(message));
            return;
        }
    }
    if (_finishing)
        [self publish];
}

// Ignore late frames and changes to the original window.
- (void)receiveFrame:(CGImageRef)frame {
    if (!frame || CGImageGetWidth(frame) != (size_t)_image.width || CGImageGetHeight(frame) != (size_t)_image.height) {
        NSString *message = UI(CAPTURE_FAILED);
        if (_image.rows)
            [self interrupt:message];
        else
            self.completed(nil, TCError(message));
        return;
    }
    if (!_timer)
        return;
    if (_image.rows && ![self checkTarget]) {
        _image.sampled = 0;
        [self showStatus:UI(RETURN_TO_WINDOW)];
        if (_finishing)
            [self publish];
        return;
    }
    CGContextDrawImage(_frame, CGRectMake(0, 0, _image.width, _image.height), frame);
    [self appendManualFrame:CGBitmapContextGetData(_frame)];
}

// Keep at most one ScreenCaptureKit request outstanding, even on a slow display.
- (void)readFrame {
    if (_reading)
        return;
    _reading = YES;
    __weak TCScrolling *weakSelf = self;
    [SCScreenshotManager captureImageWithFilter:_display.filter configuration:_config
        completionHandler:^(CGImageRef image, NSError *error) {
        if (image)
            CGImageRetain(image);
        dispatch_async(dispatch_get_main_queue(), ^{
            TCScrolling *session = weakSelf;
            if (session && session->_frame) {
                session->_reading = NO;
                [session receiveFrame:image];
            }
            if (image)
                CGImageRelease(image);
        });
    }];
}

// Sample only while TiCap or the selected application is active.
- (void)tick {
    if (!NSApp.isActive && NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier != _pid) {
        _image.sampled = 0;
        [self showStatus:UI(RETURN_TO_WINDOW)];
    } else
        [self readFrame];
}

// Include the most recent viewport when confirming with Return or the check mark.
- (void)finish:(id)sender {
    if (_finishing)
        return;
    _finishing = YES;
    if (_timer)
        [self readFrame];
    else if (_image.rows)
        [self publish];
}

// Discard without changing the pasteboard.
- (void)cancel:(id)sender {
    self.completed(nil, nil);
}

// Keep Escape and Return local to the selection session.
- (BOOL)handleKey:(NSEvent *)event {
    if (event.type != NSEventTypeKeyDown)
        return NO;
    if (!event.isARepeat) {
        if (event.keyCode == 53)
            [self cancel:nil];
        else if (event.keyCode == 36 || event.keyCode == 76)
            [self finish:nil];
    }
    return YES;
}

// Remove the frozen image and sample only the selected display's local rectangle.
- (void)start:(TCDisplay *)display area:(NSRect)area border:(NSWindow *)border tools:(TCScreenshotTools *)tools {
    _tools = tools;
    _display = display;
    _area = area;
    _border = border;
    _image.width = (int)lround(NSWidth(area) * display.scale);
    _image.height = (int)lround(NSHeight(area) * display.scale);
    if (!scrollSizeAllowed(_image.width, _image.height)) {
        self.completed(nil, TCError(UI(SCROLL_AREA_SIZE)));
        return;
    }
    _center = CGPointMake(NSMidX(area), NSMaxY(NSScreen.screens.firstObject.frame) - NSMidY(area));
    _frame = bitmapContext(_image.width, _image.height);
    if (!_frame || ![self checkTarget]) {
        self.completed(nil, TCError(UI(MAC_SCROLL_CAPTURE_FAILED)));
        return;
    }
    _config = [SCStreamConfiguration new];
    _config.sourceRect = CGRectMake(NSMinX(area) - NSMinX(display.frame), NSMaxY(display.frame) - NSMaxY(area),
                                    NSWidth(area), NSHeight(area));
    _config.width = _image.width;
    _config.height = _image.height;
    _config.showsCursor = NO;
    _config.scalesToFit = YES;
    _config.preservesAspectRatio = NO;
    _border.opaque = NO;
    _border.backgroundColor = NSColor.clearColor;
    _border.ignoresMouseEvents = YES;
    [_border setFrame:NSInsetRect(area, -2, -2) display:NO];
    _border.contentView = [[NSView alloc] initWithFrame:_border.contentView.bounds];
    _border.contentView.wantsLayer = YES;
    _border.contentView.layer.borderWidth = 2;
    _border.contentView.layer.borderColor = TCColor(BAR_MINT).CGColor;
    [_border makeKeyAndOrderFront:nil];
    [self createPreview];
    __weak TCScrolling *weakSelf = self;
    _tools.scrollAction = ^(TCTool tool) {
        if (tool == TCCancel)
            [weakSelf cancel:nil];
        else if (tool == TCCopy)
            [weakSelf finish:nil];
    };
    [_tools lockForScrolling];
    _timer = [NSTimer scheduledTimerWithTimeInterval:0.055 repeats:YES block:^(NSTimer *timer) {
        [weakSelf tick];
    }];
    [self showStatus:UI(MAC_PREPARING)];
    [self readFrame];
}

// Release native buffers and hide both panels before restoring the ordinary toolbar.
- (void)close {
    [_timer invalidate];
    [_tools hide];
    [_card orderOut:nil];
    if (_frame)
        CGContextRelease(_frame);
    _frame = NULL;
    scrollClear(&_image);
}
@end
