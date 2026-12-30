#import "ScreenshotTools.h"
#import "Toolbar.h"
#import "TiCap.h"
#import <QuartzCore/QuartzCore.h>
#include "../../common/arrow.h"

// Mark the current tool and its attributes with both a tint and a rounded fill.
static void highlightTool(NSButton *button, BOOL selected) {
    button.contentTintColor = TCColor(selected ? BAR_MINT : BAR_TEXT);
    button.layer.backgroundColor = selected ? TCColor(BAR_SELECTED).CGColor : NULL;
}

// Use the same filled outline for the toolbar icon and the draggable annotation.
NSBezierPath *TCArrowPath(NSPoint start, NSPoint tip, CGFloat width, BOOL snap, NSSize bounds) {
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

@interface TCScreenshotTools () <NSWindowDelegate>
@property CGFloat brush, grain, line, font;
@property BOOL oval;
@property(strong) NSColor *color;
@property(strong) TCBarPanel *bar, *options;
@end

@implementation TCScreenshotTools {
    int _above;
    __weak NSButton *_undo;
}

// Keep tool choices for the lifetime of one screenshot, including across resizes.
- (instancetype)init {
    if ((self = [super init])) {
        _color = NSColor.systemRedColor;
        _brush = 26;
        _grain = 9;
        _line = 3;
        _font = 22;
    }
    return self;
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
    [self showOptions];
}

// Build only the controls relevant to the selected tool.
- (void)showOptions {
    if (!self.bar)
        return;
    [self.delegate toolOptionsChanged];
    [self.options orderOut:nil];
    self.options = nil;
    if (!self.tool)
        return;
    NSArray *colors = @[NSColor.systemRedColor, NSColor.systemYellowColor, NSColor.systemBlueColor,
                        NSColor.whiteColor, NSColor.blackColor];
    NSInteger count = self.tool == TCShape ? 10 : self.tool == TCMosaic ? 6 : 8;
    self.options = TCBar(NSMakeSize(10 + 32 * count, TOOLBAR_HEIGHT), YES);
    self.options.level = self.bar.level;
    self.bar.otherRow = self.options;
    self.options.otherRow = self.bar;
    NSStackView *row = (NSStackView *)self.options.contentView;
    if (self.tool == TCShape) {
        for (NSInteger i = 0; i < 2; ++i) {
            NSButton *b = TCButton(i ? @"circle" : @"rectangle",
                i ? TCLabel(@"椭圆", @"Ellipse") : TCLabel(@"矩形", @"Rectangle"), self, @selector(option:), i);
            highlightTool(b, i == self.oval);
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
        highlightTool(b, size == value);
        [row addArrangedSubview:b];
    }
    if (self.tool == TCMosaic) {
        for (NSInteger i = 0; i < 3; ++i) {
            CGFloat grain = (CGFloat[]){5, 9, 16}[i];
            NSButton *b = TCButton(@[@"square.grid.3x3.fill", @"square.grid.2x2.fill", @"square.fill"][i],
                [NSString stringWithFormat:@"%@ %.0f", TCLabel(@"颗粒", @"Pixel size"), grain], self, @selector(option:), 20 + i);
            highlightTool(b, grain == self.grain);
            [row addArrangedSubview:b];
        }
    } else {
        NSArray *names = @[TCLabel(@"红色", @"Red"), TCLabel(@"黄色", @"Yellow"), TCLabel(@"蓝色", @"Blue"),
                           TCLabel(@"白色", @"White"), TCLabel(@"黑色", @"Black")];
        for (NSInteger i = 0; i < (NSInteger)colors.count; ++i) {
            NSButton *b = TCButton(@"circle.fill", names[i], self, @selector(option:), 30 + i);
            b.contentTintColor = colors[i];
            if ([self.color isEqual:colors[i]]) {
                b.layer.cornerRadius = 14;
                b.layer.borderWidth = 2;
                b.layer.borderColor = TCColor(BAR_MINT).CGColor;
            }
            [row addArrangedSubview:b];
        }
    }
    [self positionOptions];
    [self.options orderFrontRegardless];
}

// Restore the original style when editing an existing text annotation.
- (void)setTextColor:(NSColor *)color size:(CGFloat)size {
    self.color = color;
    self.font = size;
    [self showOptions];
}

// Keep the button highlight, options and cursor in sync for both clicks and Escape.
- (void)selectTool:(TCTool)tool {
    _tool = tool;
    NSStackView *row = (NSStackView *)self.bar.contentView;
    for (NSButton *b in row.arrangedSubviews)
        if ([b isKindOfClass:NSButton.class] && b.tag < TCUndo)
            highlightTool(b, b.tag == self.tool);
    [self showOptions];
}

// Route button commands through the same editing session as keyboard input.
- (void)press:(NSButton *)button { [self.delegate pressTool:button.tag]; }

// Dim the button until a live field or committed mark can be undone.
- (void)enableUndo:(BOOL)enabled { _undo.enabled = enabled; }

// Reserve both rows below the selection, then try above it or inside the work area.
- (void)showForArea:(NSRect)area {
    NSArray *symbols = @[@"square.grid.3x3.fill", @"square.on.circle", @"arrow.up.right", @"textformat",
                         @"arrow.uturn.backward", @"xmark", @"checkmark"];
    CGFloat width = 30 + 32 * symbols.count;
    self.bar = TCBar(NSMakeSize(width, TOOLBAR_HEIGHT), YES);
    self.bar.level = NSScreenSaverWindowLevel + 1;
    NSStackView *row = (NSStackView *)self.bar.contentView;
    [row addArrangedSubview:TCGrip(NO)];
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
        } else if (b.tag == TCUndo) {
            _undo = b;
            b.enabled = NO;
        } else if (b.tag == TCCopy) {
            b.contentTintColor = TCColor(BAR_NAVY);
            b.layer.backgroundColor = TCColor(BAR_MINT).CGColor;
        }
        [row addArrangedSubview:b];
    }
    [self positionForArea:area];
}

// Reuse the current toolbar rows and their selected tools after a resize.
- (void)positionForArea:(NSRect)area {
    if (!self.bar)
        return;
    self.bar.delegate = self;
    NSScreen *screen = TCCaptureScreen(area);
    CGFloat width = NSWidth(self.bar.frame);
    ToolbarPoint p = toolbarOrigin(TCToolbarRect(screen.visibleFrame), TCToolbarRect(area),
                                   width, TOOLBAR_HEIGHT, TOOLBAR_GAP, TOOLBAR_INSET, &_above);
    [self.bar setFrameOrigin:NSMakePoint(p.x, -p.y - TOOLBAR_HEIGHT)];
    [self.bar orderFrontRegardless];
    [self positionOptions];
    [self.options orderFrontRegardless];
}

// Hide both rows together during a resize and when the editor closes.
- (void)hide {
    self.bar.delegate = nil;
    [self.bar orderOut:nil];
    [self.options orderOut:nil];
}
@end
