#import "TiCap.h"
#include "../../common/arrow.h"

// Use the same filled outline for the toolbar icon and the draggable annotation.
static NSBezierPath *TCArrowPath(NSPoint start, NSPoint tip, CGFloat width, BOOL snap, NSSize bounds) {
    ArrowPoint points[ARROW_POINTS];
    int count = arrowOutline(points, (ArrowPoint){start.x, start.y}, (ArrowPoint){tip.x, tip.y},
                             width, snap, (ArrowPoint){bounds.width, bounds.height});
    if (!count)
        return nil;
    NSBezierPath *path = [NSBezierPath bezierPath];
    [path moveToPoint:NSMakePoint(points[0].x, points[0].y)];
    for (int i = 1; i < count; ++i)
        [path lineToPoint:NSMakePoint(points[i].x, points[i].y)];
    [path closePath];
    return path;
}

@interface TCMark : NSObject
@property TCTool kind;
@property BOOL oval;
@property CGFloat size;
@property(strong) NSColor *color;
@property(strong) NSBezierPath *path;
@property(strong) NSImage *pixels;
@property(copy) NSString *text;
@property NSRect rect, crop;
@end

@implementation TCMark

// Store brush paths and a small pixel grid, never a full undo bitmap.
- (void)drawIn:(NSRect)area {
    [NSGraphicsContext saveGraphicsState];
    NSRect bounds = {NSZeroPoint, self.crop.size};
    CGContextTranslateCTM(NSGraphicsContext.currentContext.CGContext,
                          self.crop.origin.x - area.origin.x, self.crop.origin.y - area.origin.y);
    NSRectClip(bounds);
    if (self.kind == TCMosaic) {
        CGContextRef dc = NSGraphicsContext.currentContext.CGContext;
        CGContextSetLineCap(dc, kCGLineCapRound);
        CGContextSetLineJoin(dc, kCGLineJoinRound);
        CGContextSetLineWidth(dc, self.size);
        CGContextAddPath(dc, self.path.CGPath);
        CGContextReplacePathWithStrokedPath(dc);
        CGContextClip(dc);
        NSGraphicsContext.currentContext.imageInterpolation = NSImageInterpolationNone;
        [self.pixels drawInRect:bounds];
    } else if (self.kind == TCShape) {
        NSBezierPath *path = self.oval ? [NSBezierPath bezierPathWithOvalInRect:self.rect] :
            [NSBezierPath bezierPathWithRect:self.rect];
        [self.color setStroke];
        path.lineWidth = self.size;
        [path stroke];
    } else if (self.kind == TCArrow) {
        [self.color setFill];
        [self.path fill];
    } else if (self.kind == TCText) {
        [self.text drawInRect:self.rect withAttributes:@{NSForegroundColorAttributeName:self.color,
            NSFontAttributeName:[NSFont systemFontOfSize:self.size]}];
    }
    [NSGraphicsContext restoreGraphicsState];
}
@end

@interface TCEditor () <NSWindowDelegate>
@property NSRect area;
@property NSPoint start;
@property CGFloat scale, brush, grain, line, font;
@property BOOL oval;
@property TCTool tool;
@property(strong) NSImage *image;
@property(strong) NSArray<TCDisplay *> *displays;
@property(strong) NSColor *color;
@property(strong) NSMutableArray<TCMark *> *marks;
@property(strong) TCMark *pending;
@property(strong) NSTextField *field;
@property(strong) TCBarPanel *bar, *options;
@end

@implementation TCEditor {
    int _above;
}

// Compose selected portions of every display at the highest participating scale.
- (instancetype)initWithArea:(NSRect)area displays:(NSArray<TCDisplay *> *)displays {
    if ((self = [super init])) {
        _displays = displays;
        _marks = [NSMutableArray array];
        _color = NSColor.systemRedColor;
        _brush = 26;
        _grain = 9;
        _line = 3;
        _font = 22;
        [self resizeTo:area];
    }
    return self;
}

// Redraw from the frozen displays so undo cannot affect the original capture.
- (void)rebuild {
    NSRect area = self.area;
    self.image = TCBitmap(area.size, self.scale, ^{
        NSRect bounds = {NSZeroPoint, area.size};
        [NSColor.blackColor setFill];
        NSRectFill(bounds);
        for (TCDisplay *display in self.displays) {
            if (NSIntersectsRect(display.frame, area))
                [display.image drawInRect:NSOffsetRect(display.frame, -area.origin.x, -area.origin.y)];
        }
        for (TCMark *mark in self.marks)
            [mark drawIn:area];
    });
}

// During a resize the canvas already shows the frozen desktop. Replay just the marks over it.
- (void)drawInArea:(NSRect)area {
    if (NSEqualRects(area, self.area)) {
        [self.image drawInRect:(NSRect){NSZeroPoint, area.size}];
        [self.pending drawIn:area];
    } else {
        for (TCMark *mark in self.marks)
            [mark drawIn:area];
    }
}

// Commit one gesture and refresh the visible selection.
- (void)commit:(TCMark *)mark {
    [self.marks addObject:mark];
    [self rebuild];
    self.changed();
}

// Undo a pending text field or the last committed gesture.
- (void)undo {
    if (self.field) {
        [self.field removeFromSuperview];
        self.field = nil;
    } else if (self.marks.count) {
        [self.marks removeLastObject];
        [self rebuild];
    }
    self.pending = nil;
    self.changed();
}

// Use the AppKit field editor for input method composition and keyboard editing.
- (BOOL)finishText {
    NSTextField *field = self.field;
    if (!field)
        return NO;
    NSString *text = field.currentEditor ? [field.currentEditor.string copy] : field.stringValue;
    NSRect rect = [field.window convertRectToScreen:[field convertRect:field.bounds toView:nil]];
    [field removeFromSuperview];
    self.field = nil;
    if (text.length) {
        TCMark *mark = [TCMark new];
        mark.kind = TCText;
        mark.crop = self.area;
        mark.size = field.font.pointSize;
        mark.color = field.textColor;
        mark.text = text;
        mark.rect = NSInsetRect(NSOffsetRect(rect, -self.area.origin.x, -self.area.origin.y), 3, 1);
        [self commit:mark];
    }
    return YES;
}

// Start an annotation at a point inside the selection, local to the output image.
- (void)mouseDown:(NSPoint)point view:(NSView *)view {
    [self finishText];
    if (!NSPointInRect(point, self.area) || !self.tool)
        return;
    if (self.tool == TCText) {
        NSRect room = NSIntersectionRect(self.area, view.window.frame);
        CGFloat font = MIN(self.font, MAX(1, floor((room.size.height - 6) * 0.7)));
        CGFloat x = MAX(NSMinX(room), MIN(point.x, NSMaxX(room) - 3 * font));
        CGFloat h = MIN(room.size.height, ceil(font * 1.45) + 6);
        CGFloat y = MAX(NSMinY(room), MIN(point.y - h / 2, NSMaxY(room) - h));
        NSRect rect = NSMakeRect(x, y, NSMaxX(room) - x, h);
        self.field = [[NSTextField alloc] initWithFrame:[view.window convertRectFromScreen:rect]];
        self.field.font = [NSFont systemFontOfSize:font];
        self.field.textColor = self.color;
        self.field.backgroundColor = [self.color isEqual:NSColor.blackColor] ? NSColor.whiteColor : NSColor.blackColor;
        self.field.usesSingleLineMode = YES;
        [view addSubview:self.field];
        [view.window makeFirstResponder:self.field];
        return;
    }
    self.start = NSMakePoint(point.x - self.area.origin.x, point.y - self.area.origin.y);
    TCMark *mark = [TCMark new];
    mark.kind = self.tool;
    mark.crop = self.area;
    mark.size = self.tool == TCMosaic ? self.brush : self.line;
    mark.color = self.color;
    mark.oval = self.oval;
    if (self.tool == TCMosaic) {
        mark.path = [NSBezierPath bezierPath];
        [mark.path moveToPoint:self.start];
        [mark.path relativeLineToPoint:NSMakePoint(0.01, 0)];
        mark.pixels = TCBitmap(self.area.size, 1 / self.grain, ^{
            NSGraphicsContext.currentContext.imageInterpolation = NSImageInterpolationHigh;
            [self.image drawInRect:(NSRect){NSZeroPoint, self.area.size}];
        });
    }
    self.pending = mark;
}

// Clip drags at the selection boundary and ignore empty outlines.
- (void)drag:(NSPoint)point shift:(BOOL)shift finished:(BOOL)finished {
    TCMark *mark = self.pending;
    if (!mark)
        return;
    NSPoint end = NSMakePoint(MAX(0, MIN(self.area.size.width, point.x - self.area.origin.x)),
                              MAX(0, MIN(self.area.size.height, point.y - self.area.origin.y)));
    if (mark.kind == TCMosaic)
        [mark.path lineToPoint:end];
    else if (mark.kind == TCArrow)
        mark.path = TCArrowPath(self.start, end, mark.size, shift, self.area.size);
    else
        mark.rect = NSMakeRect(MIN(end.x, self.start.x), MIN(end.y, self.start.y),
                               fabs(end.x - self.start.x), fabs(end.y - self.start.y));
    if (finished) {
        self.pending = nil;
        if (mark.path || !NSIsEmptyRect(mark.rect)) {
            [self commit:mark];
            return;
        }
    }
    self.changed();
}

// Follow the main toolbar while its handle is dragged.
- (void)windowDidMove:(NSNotification *)notification { [self positionOptions]; }

// Keep the second row on the same display when the grip moves across screens.
- (void)positionOptions {
    if (!self.options)
        return;
    NSSize size = self.options.frame.size;
    ToolbarPoint p = toolbarOptionsOrigin(TCToolbarRect(self.bar.screen.visibleFrame), TCToolbarRect(self.bar.frame),
                                          size.width, size.height, TOOLBAR_GAP, &_above);
    [self.options setFrameOrigin:NSMakePoint(p.x, -p.y - size.height)];
}

// Update the active group and preserve the selected color across shape and text tools.
- (void)option:(NSButton *)button {
    NSInteger tag = button.tag, index = tag % 10;
    if (tag < 10)
        self.oval = index == 1;
    else if (tag < 20) {
        if (self.tool == TCMosaic)
            self.brush = (CGFloat[]){14, 26, 46}[index];
        else if (self.tool == TCShape || self.tool == TCArrow)
            self.line = (CGFloat[]){1, 3, 6}[index];
        else
            self.font = (CGFloat[]){15, 22, 32}[index];
    } else if (tag < 30)
        self.grain = (CGFloat[]){5, 9, 16}[index];
    else
        self.color = button.contentTintColor;
    if (self.field) {
        self.field.textColor = self.color;
        self.field.backgroundColor = [self.color isEqual:NSColor.blackColor] ? NSColor.whiteColor : NSColor.blackColor;
        NSRect room = [self.field.window convertRectFromScreen:NSIntersectionRect(self.area, self.field.window.frame)];
        NSRect rect = self.field.frame;
        CGFloat font = MIN(self.font, MAX(1, floor((room.size.height - 6) * 0.7)));
        rect.size.height = MIN(room.size.height, ceil(font * 1.45) + 6);
        rect.origin.y = MIN(rect.origin.y, NSMaxY(room) - rect.size.height);
        self.field.frame = rect;
        self.field.font = [NSFont systemFontOfSize:font];
    }
    [self showOptions];
}

// Build only the controls relevant to the selected tool.
- (void)showOptions {
    self.brushChanged(self.tool == TCMosaic ? self.brush : 0);
    [self.options orderOut:nil];
    self.options = nil;
    if (!self.tool)
        return;
    NSArray *colors = @[NSColor.systemRedColor, NSColor.systemYellowColor, NSColor.systemBlueColor,
                        NSColor.whiteColor, NSColor.blackColor];
    NSInteger count = self.tool == TCShape ? 10 : self.tool == TCMosaic ? 6 : 8;
    self.options = TCBar(NSMakeSize(10 + 32 * count, TOOLBAR_HEIGHT));
    self.options.level = self.bar.level;
    self.bar.otherRow = self.options;
    self.options.otherRow = self.bar;
    NSStackView *row = (NSStackView *)self.options.contentView;
    if (self.tool == TCShape) {
        for (NSInteger i = 0; i < 2; ++i) {
            NSButton *b = TCButton(i ? @"circle" : @"rectangle",
                i ? TCLabel(@"椭圆", @"Ellipse") : TCLabel(@"矩形", @"Rectangle"), self, @selector(option:), i);
            b.contentTintColor = i == self.oval ? NSColor.systemMintColor : NSColor.whiteColor;
            [row addArrangedSubview:b];
        }
    }
    BOOL stroke = self.tool == TCShape || self.tool == TCArrow;
    CGFloat value = self.tool == TCMosaic ? self.brush : stroke ? self.line : self.font;
    for (NSInteger i = 0; i < 3; ++i) {
        CGFloat size = self.tool == TCMosaic ? (CGFloat[]){14, 26, 46}[i] :
            stroke ? (CGFloat[]){1, 3, 6}[i] : (CGFloat[]){15, 22, 32}[i];
        NSString *hint = self.tool == TCText ? TCLabel(@"字号", @"Text size") :
            stroke ? TCLabel(@"线宽", @"Line width") : TCLabel(@"笔刷", @"Brush");
        NSButton *b = TCButton(self.tool == TCText ? @"textformat" : @"circle.fill",
            [NSString stringWithFormat:@"%@ %.0f", hint, size], self, @selector(option:), 10 + i);
        b.symbolConfiguration = [NSImageSymbolConfiguration configurationWithPointSize:7 + 4 * i weight:NSFontWeightMedium];
        b.contentTintColor = size == value ? NSColor.systemMintColor : NSColor.whiteColor;
        [row addArrangedSubview:b];
    }
    if (self.tool == TCMosaic) {
        for (NSInteger i = 0; i < 3; ++i) {
            CGFloat grain = (CGFloat[]){5, 9, 16}[i];
            NSButton *b = TCButton(@[@"square.grid.3x3.fill", @"square.grid.2x2.fill", @"square.fill"][i],
                [NSString stringWithFormat:@"%@ %.0f", TCLabel(@"颗粒", @"Pixel size"), grain], self, @selector(option:), 20 + i);
            b.contentTintColor = grain == self.grain ? NSColor.systemMintColor : NSColor.whiteColor;
            [row addArrangedSubview:b];
        }
    } else {
        for (NSInteger i = 0; i < (NSInteger)colors.count; ++i) {
            NSButton *b = TCButton([self.color isEqual:colors[i]] ? @"checkmark.circle.fill" : @"circle.fill",
                TCLabel(@"颜色", @"Color"), self, @selector(option:), 30 + i);
            b.contentTintColor = colors[i];
            [row addArrangedSubview:b];
        }
    }
    [self positionOptions];
    [self.options orderFrontRegardless];
}

// Forward completion to the selector and keep tool changes inside this editing session.
- (void)press:(NSButton *)button {
    if (button.tag == TCUndo) {
        [self undo];
    } else if (button.tag >= TCCancel) {
        self.action(button.tag);
    } else {
        [self finishText];
        self.tool = self.tool == button.tag ? TCNone : button.tag;
        NSStackView *row = (NSStackView *)self.bar.contentView;
        for (NSButton *b in row.arrangedSubviews)
            if ([b isKindOfClass:NSButton.class] && b.tag < TCUndo)
                b.contentTintColor = b.tag == self.tool ? NSColor.systemMintColor : NSColor.whiteColor;
        [self showOptions];
    }
}

// Reserve both rows below the selection, then try above it or inside the work area.
- (void)showToolsOn:(NSScreen *)screen {
    NSArray *symbols = @[@"square.grid.3x3.fill", @"square.on.circle", @"arrow.up.right", @"textformat",
                         @"arrow.uturn.backward", @"xmark", @"checkmark"];
    CGFloat width = 30 + 32 * symbols.count;
    self.bar = TCBar(NSMakeSize(width, TOOLBAR_HEIGHT));
    self.bar.level = NSScreenSaverWindowLevel + 1;
    self.bar.delegate = self;
    NSStackView *row = (NSStackView *)self.bar.contentView;
    [row addArrangedSubview:TCGrip()];
    NSArray *hints = @[TCLabel(@"马赛克", @"Mosaic"), TCLabel(@"圈出重点", @"Highlight Area"),
        TCLabel(@"箭头", @"Arrow"), TCLabel(@"文字", @"Text"), TCLabel(@"撤销 (⌘Z)", @"Undo (⌘Z)"),
        TCLabel(@"取消截图", @"Cancel screenshot"), TCLabel(@"复制 (Return)", @"Copy (Return)")];
    for (NSInteger i = 0; i < (NSInteger)symbols.count; ++i) {
        NSButton *b = TCButton(symbols[i], hints[i], self, @selector(press:), i + 1);
        if (b.tag == TCArrow) {
            NSImage *icon = [NSImage imageWithSize:NSMakeSize(20, 20) flipped:NO drawingHandler:^BOOL(NSRect rect) {
                [NSColor.blackColor setFill];
                [TCArrowPath(NSMakePoint(1, 1), NSMakePoint(19, 19), 3, NO, rect.size) fill];
                return YES;
            }];
            icon.template = YES;
            b.image = icon;
        } else if (b.tag == TCCancel)
            b.contentTintColor = NSColor.systemRedColor;
        if (b.tag == TCCopy)
            b.contentTintColor = NSColor.systemMintColor;
        [row addArrangedSubview:b];
    }
    [self positionToolsOn:screen];
}

// Reuse the current toolbar rows and their selected tools after a resize.
- (void)positionToolsOn:(NSScreen *)screen {
    CGFloat width = NSWidth(self.bar.frame);
    ToolbarPoint p = toolbarOrigin(TCToolbarRect(screen.visibleFrame), TCToolbarRect(self.area),
                                   width, TOOLBAR_HEIGHT, TOOLBAR_GAP, TOOLBAR_INSET, &_above);
    [self.bar setFrameOrigin:NSMakePoint(p.x, -p.y - TOOLBAR_HEIGHT)];
    [self.bar orderFrontRegardless];
    [self positionOptions];
    [self.options orderFrontRegardless];
}

// Finish live text in its original coordinates before the crop starts changing.
- (void)beginResize {
    [self finishText];
    [self.bar orderOut:nil];
    [self.options orderOut:nil];
}

// Render at the highest scale of the displays included in the new crop.
- (void)resizeTo:(NSRect)area {
    if (!NSEqualRects(self.area, area)) {
        self.area = area;
        self.scale = 1;
        for (TCDisplay *display in self.displays)
            if (NSIntersectsRect(display.frame, area))
                self.scale = MAX(self.scale, display.scale);
        [self rebuild];
    }
    if (self.bar)
        [self positionToolsOn:TCScreenAt(NSEvent.mouseLocation)];
}

// Remove editor-only controls before returning to selection or copying the image.
- (void)close {
    if (self.tool == TCMosaic && self.brushChanged)
        self.brushChanged(0);
    self.bar.delegate = nil;
    [self.field removeFromSuperview];
    [self.bar orderOut:nil];
    [self.options orderOut:nil];
}
@end
