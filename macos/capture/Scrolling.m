#import "Scrolling.h"
#import "Desktop.h"
#import "TiCap.h"
#import "ui/Toolbar.h"
#import "ui/ScreenshotTools.h"
#import <Carbon/Carbon.h>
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
    TCScreenshotTools *_tools;
    TCBarPanel *_card, *_info;
    NSMutableArray<NSPanel *> *_shades;
    NSTextField *_status, *_size;
    NSImageView *_thumbnail;
    CAShapeLayer *_viewport;
    NSTimer *_timer;
    id _wheelMonitor, _activationMonitor;
    EventHandlerRef _keyHandler;
    EventHotKeyRef _escapeKey, _enterKeys[2];
    BOOL _finishing, _reading, _active;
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
    CGFloat cardWidth = PREVIEW_WIDTH + 2 * PREVIEW_PAD;
    CGFloat footer = PREVIEW_GAP + PREVIEW_INFO_HEIGHT;
    CGFloat x = NSMaxX(_area) + 10, bottom = NSMinY(work) + 10, top = NSMaxY(work) - 10;
    if (x + cardWidth > NSMaxX(work)) {
        x = NSMinX(_area) - cardWidth - 10;
        if (x < NSMinX(work))
            x = NSMaxX(work) - cardWidth - 10;
    }
    if (x < NSMaxX(bar) && x + cardWidth > NSMinX(bar)) {
        if (top - NSMaxY(bar) > NSMinY(bar) - bottom)
            bottom = NSMaxY(bar) + 10;
        else
            top = NSMinY(bar) - 10;
    }
    CGFloat scale = _display.scale;
    CGFloat maxHeight = MIN(560, top - bottom - 2 * PREVIEW_PAD - footer);
    CGFloat fit = MIN(1, MIN(PREVIEW_WIDTH * scale / _image.columns, maxHeight * scale / _image.rows));
    int w = MAX(1, (int)(_image.columns * fit)), h = MAX(1, (int)(_image.rows * fit));
    CGFloat width = w / scale, height = h / scale;
    CGFloat cardHeight = height + 2 * PREVIEW_PAD;
    CGFloat y = MAX(bottom, MIN(NSMaxY(_area), top) - cardHeight - footer);
    [_card setFrame:NSMakeRect(x, y + footer, cardWidth, cardHeight) display:NO];
    [_info setFrameOrigin:NSMakePoint(x, y)];
    _thumbnail.frame = NSMakeRect((cardWidth - width) / 2, PREVIEW_PAD, width, height);
    _thumbnail.image = [self renderWidth:w height:h scale:scale];
    CGFloat vw = MIN(width, MAX(2, width * _image.width / _image.columns));
    CGFloat vh = MIN(height, MAX(2, height * _image.height / _image.rows));
    CGFloat vx = _image.direction == SCROLL_RIGHT ? NSMaxX(_thumbnail.frame) - vw : NSMinX(_thumbnail.frame);
    CGFloat vy = _image.direction == SCROLL_UP ? NSMaxY(_thumbnail.frame) - vh : NSMinY(_thumbnail.frame);
    _viewport.frame = NSMakeRect(vx, vy, vw, vh);
    _viewport.path = [NSBezierPath bezierPathWithRect:NSInsetRect(_viewport.bounds, 0.5, 0.5)].CGPath;
    _size.stringValue = [NSString stringWithFormat:@"%d × %d", _image.columns, _image.rows];
    [_card orderFrontRegardless];
    [_info orderFrontRegardless];
}

// Display capture guidance below the preview.
- (void)showStatus:(NSString *)text warning:(BOOL)warning {
    _status.stringValue = text;
    _status.textColor = TCColor(warning ? BAR_RED : BAR_MINT);
}

// A nonactivating panel absorbs clicks without taking focus from the scrolling app.
- (void)addShade:(NSRect)frame {
    if (NSIsEmptyRect(frame))
        return;
    NSPanel *shade = [[NSPanel alloc] initWithContentRect:frame
        styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
        backing:NSBackingStoreBuffered defer:NO];
    shade.level = NSScreenSaverWindowLevel - 1;
    shade.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
    shade.hidesOnDeactivate = NO;
    shade.hasShadow = NO;
    shade.opaque = NO;
    shade.backgroundColor = [NSColor colorWithWhite:0 alpha:0.5];
    [_shades addObject:shade];
}

// Leave a real opening for clicks, scroll gestures and scrollbar dragging.
- (void)createPreview {
    _shades = [NSMutableArray array];
    for (NSScreen *screen in NSScreen.screens) {
        NSRect r = screen.frame, strip;
        if (!NSIntersectsRect(r, _area)) {
            [self addShade:r];
            continue;
        }
        NSDivideRect(r, &strip, &r, NSMinX(_area) - NSMinX(r), NSMinXEdge);
        [self addShade:strip];
        NSDivideRect(r, &strip, &r, NSMaxX(r) - NSMaxX(_area), NSMaxXEdge);
        [self addShade:strip];
        NSDivideRect(r, &strip, &r, NSMinY(_area) - NSMinY(r), NSMinYEdge);
        [self addShade:strip];
        NSDivideRect(r, &strip, &r, NSMaxY(r) - NSMaxY(_area), NSMaxYEdge);
        [self addShade:strip];
    }
    CGFloat width = PREVIEW_WIDTH + 2 * PREVIEW_PAD;
    _card = TCBar(NSMakeSize(width, 100), NO);
    _info = TCBar(NSMakeSize(width, PREVIEW_INFO_HEIGHT), NO);
    _card.level = _info.level = NSScreenSaverWindowLevel + 1;
    _card.ignoresMouseEvents = _info.ignoresMouseEvents = YES;
    _info.contentView.layer.borderWidth = 0;
    _info.contentView.layer.cornerRadius = 8;
    _info.contentView.layer.backgroundColor = [TCColor(BAR_NAVY) colorWithAlphaComponent:0.9].CGColor;
    _info.hasShadow = NO;
    _status = [NSTextField labelWithString:@""];
    _status.frame = NSMakeRect(3, 4, width - 6, 17);
    _status.alignment = NSTextAlignmentCenter;
    _status.lineBreakMode = NSLineBreakByTruncatingTail;
    _thumbnail = [NSImageView new];
    _viewport = [CAShapeLayer layer];
    _viewport.contentsScale = _display.scale;
    _viewport.zPosition = 1;
    _viewport.fillColor = nil;
    _size = [NSTextField labelWithString:@""];
    _size.frame = NSMakeRect(0, 22, width, 17);
    _size.alignment = NSTextAlignmentCenter;
    _size.textColor = TCColor(BAR_MUTED);
    _size.font = [NSFont monospacedDigitSystemFontOfSize:12 weight:NSFontWeightMedium];
    [_card.contentView addSubview:_thumbnail];
    [_card.contentView.layer addSublayer:_viewport];
    [_info.contentView addSubview:_size];
    [_info.contentView addSubview:_status];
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
    [self showStatus:reason warning:YES];
    if (_finishing)
        [self publish];
}

// Follow the user's gesture and keep the last good seam until the content overlaps again.
- (void)appendManualFrame:(const uint32_t *)pixels {
    if (!scrollStable(&_image, pixels)) {
        int result = scrollAppend(&_image, pixels);
        if (_wheelMonitor && (_image.direction || _image.rollbackDirection)) {
            [NSEvent removeMonitor:_wheelMonitor];
            _wheelMonitor = nil;
        }
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        if (result == SCROLL_ADDED)
            [self updatePreview];
        _viewport.strokeColor = TCColor(_image.recovering ? BAR_RED : BAR_MINT).CGColor;
        _viewport.lineDashPattern = _image.recovering ? @[@3, @3] : nil;
        [CATransaction commit];
        if (result == SCROLL_ADDED || result == SCROLL_STILL) {
            NSArray *hints = @[UI(SCROLL_IN_SELECTION), UI(SCROLL_DOWN),
                UI(SCROLL_UP), UI(SCROLL_RIGHT), UI(SCROLL_LEFT)];
            [self showStatus:hints[_image.direction] warning:NO];
        } else if (result == SCROLL_UNCLEAR) {
            NSArray *hints = @[UI(SCROLL_RECOVER), UI(SCROLL_RECOVER_DOWN),
                UI(SCROLL_RECOVER_UP), UI(SCROLL_RECOVER_RIGHT), UI(SCROLL_RECOVER_LEFT)];
            [self showStatus:hints[_image.recoveryDirection] warning:YES];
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
        [self showStatus:UI(RETURN_TO_WINDOW) warning:YES];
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

// Release both Return keys and the shades whenever the user switches away.
- (void)setCaptureActive:(BOOL)active {
    if (active == _active)
        return;
    _active = active;
    for (NSPanel *shade in _shades) {
        if (active)
            [shade orderFrontRegardless];
        else
            [shade orderOut:nil];
    }
    const UInt32 codes[] = {kVK_Return, kVK_ANSI_KeypadEnter};
    for (int i = 0; i < 2; ++i) {
        if (active && _keyHandler) {
            EventHotKeyID key = {'TCSC', codes[i]};
            RegisterEventHotKey(codes[i], 0, key, GetApplicationEventTarget(), kEventHotKeyExclusive, &_enterKeys[i]);
        } else if (_enterKeys[i]) {
            UnregisterEventHotKey(_enterKeys[i]);
            _enterKeys[i] = NULL;
        }
    }
}

// Recheck the foreground application before accepting a queued key event.
- (BOOL)syncFocus {
    [self setCaptureActive:NSApp.isActive || NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier == _pid];
    return _active;
}

// Sample only while TiCap or the selected application is active.
- (void)tick {
    if (![self syncFocus]) {
        _image.sampled = 0;
        [self showStatus:UI(RETURN_TO_WINDOW) warning:YES];
    } else
        [self readFrame];
}

// Include the most recent viewport when confirming with Return or the check mark.
- (void)finish {
    if (_finishing)
        return;
    _finishing = YES;
    if (_timer)
        [self readFrame];
    else if (_image.rows)
        [self publish];
}

// Discard without changing the pasteboard.
- (void)cancel {
    self.completed(nil, nil);
}

// Handle capture shortcuts while the underlying application has keyboard focus.
static OSStatus scrollHotkey(EventHandlerCallRef next, EventRef event, void *context) {
    EventHotKeyID key;
    if (GetEventParameter(event, kEventParamDirectObject, typeEventHotKeyID, NULL,
                          sizeof(key), NULL, &key) != noErr || key.signature != 'TCSC')
        return eventNotHandledErr;
    TCScrolling *session = (__bridge TCScrolling *)context;
    if (key.id == kVK_Escape)
        [session cancel];
    else if ([session syncFocus])
        [session finish];
    return noErr;
}

// Keep handling local keys when the system shortcut is unavailable.
- (BOOL)handleKey:(NSEvent *)event {
    if (event.type != NSEventTypeKeyDown)
        return NO;
    if (!event.isARepeat) {
        if (event.keyCode == 53)
            [self cancel];
        else if (event.keyCode == 36 || event.keyCode == 76)
            [self finish];
    }
    return YES;
}

// Remove the frozen image and sample only the selected display's local rectangle.
- (void)start:(TCDisplay *)display area:(NSRect)area border:(NSWindow *)border tools:(TCScreenshotTools *)tools {
    _tools = tools;
    _display = display;
    _area = area;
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
    border.opaque = NO;
    border.backgroundColor = NSColor.clearColor;
    border.ignoresMouseEvents = YES;
    [border setFrame:NSInsetRect(area, -2, -2) display:NO];
    border.contentView = [[NSView alloc] initWithFrame:border.contentView.bounds];
    border.contentView.wantsLayer = YES;
    border.contentView.layer.borderWidth = 2;
    border.contentView.layer.borderColor = TCColor(BAR_MINT).CGColor;
    [border makeKeyAndOrderFront:nil];
    [self createPreview];
    __weak TCScrolling *weakSelf = self;
    _tools.scrollAction = ^(TCTool tool) {
        if (tool == TCCancel)
            [weakSelf cancel];
        else if (tool == TCCopy)
            [weakSelf finish];
    };
    [_tools lockForScrolling];
    EventTypeSpec type = {kEventClassKeyboard, kEventHotKeyPressed};
    if (InstallApplicationEventHandler(scrollHotkey, 1, &type, (__bridge void *)self, &_keyHandler) == noErr) {
        EventHotKeyID key = {'TCSC', kVK_Escape};
        RegisterEventHotKey(kVK_Escape, 0, key, GetApplicationEventTarget(), kEventHotKeyExclusive, &_escapeKey);
    }
    _activationMonitor = [NSWorkspace.sharedWorkspace.notificationCenter
        addObserverForName:NSWorkspaceDidActivateApplicationNotification object:nil queue:NSOperationQueue.mainQueue
        usingBlock:^(NSNotification *note) { [weakSelf syncFocus]; }];
    [self syncFocus];
    _wheelMonitor = [NSEvent addGlobalMonitorForEventsMatchingMask:NSEventMaskScrollWheel handler:^(NSEvent *event) {
        TCScrolling *session = weakSelf;
        if (!session || !NSPointInRect(NSEvent.mouseLocation, session->_area))
            return;
        CGFloat x = event.scrollingDeltaX, y = event.scrollingDeltaY;
        if (fabs(x) > fabs(y))
            session->_image.wheelDirection = x < 0 ? SCROLL_RIGHT : SCROLL_LEFT;
        else if (y)
            session->_image.wheelDirection = y < 0 ? SCROLL_DOWN : SCROLL_UP;
    }];
    _timer = [NSTimer scheduledTimerWithTimeInterval:0.055 repeats:YES block:^(NSTimer *timer) {
        [weakSelf tick];
    }];
    [self showStatus:UI(MAC_PREPARING) warning:NO];
    [self readFrame];
}

// Release native buffers and hide both panels before restoring the ordinary toolbar.
- (void)close {
    [_timer invalidate];
    if (_activationMonitor) [NSWorkspace.sharedWorkspace.notificationCenter removeObserver:_activationMonitor];
    [self setCaptureActive:NO];
    if (_wheelMonitor) [NSEvent removeMonitor:_wheelMonitor];
    if (_escapeKey) UnregisterEventHotKey(_escapeKey);
    if (_keyHandler) RemoveEventHandler(_keyHandler);
    [_tools hide];
    [_card orderOut:nil];
    [_info orderOut:nil];
    if (_frame)
        CGContextRelease(_frame);
    _frame = NULL;
    scrollClear(&_image);
}
@end
