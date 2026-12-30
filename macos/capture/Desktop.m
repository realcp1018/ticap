#import "TiCap.h"

// Use AppKit screen points everywhere except the local ScreenCaptureKit source rectangle.
NSScreen *TCScreenAt(NSPoint point) {
    for (NSScreen *screen in NSScreen.screens)
        if (NSPointInRect(point, screen.frame))
            return screen;
    return NSScreen.mainScreen;
}

// Include negative origins and gaps in an all-display capture.
NSRect TCDesktopBounds(void) {
    NSRect bounds = NSZeroRect;
    for (NSScreen *screen in NSScreen.screens)
        bounds = NSUnionRect(bounds, screen.frame);
    return bounds;
}

// Provide a localized error for failures without a framework error object.
NSError *TCError(NSString *message) {
    return [NSError errorWithDomain:@"app.ticap.TiCap" code:1
                          userInfo:@{NSLocalizedDescriptionKey:message}];
}

// Draw in points at an explicit resolution, independent of the monitor hosting the UI.
NSImage *TCBitmap(NSSize size, CGFloat scale, void (^draw)(void)) {
    NSInteger w = MAX(1, lround(size.width * scale)), h = MAX(1, lround(size.height * scale));
    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:w
        pixelsHigh:h bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
        colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    NSGraphicsContext *context = rep ? [NSGraphicsContext graphicsContextWithBitmapImageRep:rep] : nil;
    if (!context)
        return nil;
    [NSGraphicsContext saveGraphicsState];
    NSGraphicsContext.currentContext = context;
    CGContextScaleCTM(context.CGContext, w / size.width, h / size.height);
    draw();
    [NSGraphicsContext restoreGraphicsState];
    rep.size = size;
    NSImage *image = [[NSImage alloc] initWithSize:size];
    image.cacheMode = NSImageCacheNever;
    [image addRepresentation:rep];
    return image;
}

@implementation TCDisplay

// Match a capture device by ID, preserving each display's own Retina scale.
+ (TCDisplay *)displayForScreen:(NSScreen *)screen content:(SCShareableContent *)content {
    CGDirectDisplayID number = [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
    SCDisplay *device = nil;
    for (SCDisplay *candidate in content.displays)
        if (candidate.displayID == number)
            device = candidate;
    if (!device)
        return nil;
    NSMutableArray *excluded = [NSMutableArray array];
    for (SCRunningApplication *app in content.applications)
        if (app.processID == NSProcessInfo.processInfo.processIdentifier)
            [excluded addObject:app];
    TCDisplay *display = [TCDisplay new];
    display.frame = screen.frame;
    display.scale = screen.backingScaleFactor;
    display.filter = [[SCContentFilter alloc] initWithDisplay:device excludingApplications:excluded
                                           exceptingWindows:@[]];
    return display;
}

// Wait for every screen before showing any selection windows over the desktop.
+ (void)freeze:(void (^)(NSArray<TCDisplay *> *, NSError *))completion {
    [SCShareableContent getShareableContentWithCompletionHandler:^(SCShareableContent *content, NSError *error) {
        dispatch_async(dispatch_get_main_queue(), ^{
            if (!content) {
                completion(nil, error);
                return;
            }
            NSMutableArray *displays = [NSMutableArray array];
            dispatch_group_t group = dispatch_group_create();
            __block NSError *failure;
            for (NSScreen *screen in NSScreen.screens) {
                TCDisplay *display = [self displayForScreen:screen content:content];
                if (!display)
                    continue;
                [displays addObject:display];
                SCStreamConfiguration *config = [SCStreamConfiguration new];
                config.width = lround(display.frame.size.width * display.scale);
                config.height = lround(display.frame.size.height * display.scale);
                config.showsCursor = NO;
                dispatch_group_enter(group);
                [SCScreenshotManager captureImageWithFilter:display.filter configuration:config
                    completionHandler:^(CGImageRef pixels, NSError *problem) {
                        if (pixels)
                            CGImageRetain(pixels);
                        dispatch_async(dispatch_get_main_queue(), ^{
                            if (pixels) {
                                display.image = [[NSImage alloc] initWithCGImage:pixels size:display.frame.size];
                                CGImageRelease(pixels);
                            } else {
                                failure = problem ?: TCError(TCLabel(@"无法获取屏幕画面。", @"Could not capture the display."));
                            }
                            dispatch_group_leave(group);
                        });
                    }];
            }
            dispatch_group_notify(group, dispatch_get_main_queue(), ^{
                if (!displays.count || displays.count != NSScreen.screens.count)
                    failure = TCError(TCLabel(@"显示器布局已变化，请重试。", @"Display layout changed. Try again."));
                completion(failure ? nil : displays, failure);
            });
        });
    }];
}
@end
