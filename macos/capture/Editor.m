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
@property(weak) TCMark *previousText, *nextText;
@property NSRect rect, crop;
@end

@implementation TCMark

// Recover the field frame in screen coordinates, even after the crop has moved.
- (NSRect)textFrame {
    return NSInsetRect(NSOffsetRect(self.rect, self.crop.origin.x, self.crop.origin.y), -3, -1);
}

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

@interface TCEditor () <NSWindowDelegate, NSTextFieldDelegate>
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
@property(strong) TCMark *editedText, *hoveredText;
@property(strong) NSTextField *field;
@property(strong) NSButton *removeButton;
@property(strong) TCBarPanel *bar, *options;
@end

enum { TCTextStill, TCMoveField, TCMoveMark };

@implementation TCEditor {
    int _above;
    int _textDrag;
    NSPoint _grab, _textDragStart;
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

// Keep revisions at the original drawing position and omit deleted or actively edited text.
- (TCMark *)visibleMark:(TCMark *)mark {
    if (mark.previousText)
        return nil;
    while (mark.nextText)
        mark = mark.nextText;
    return mark == self.editedText || (mark.kind == TCText && !mark.text.length) ? nil : mark;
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
            [[self visibleMark:mark] drawIn:area];
    });
}

// During a resize the canvas already shows the frozen desktop. Replay just the marks over it.
- (void)drawInArea:(NSRect)area {
    if (NSEqualRects(area, self.area)) {
        [self.image drawInRect:(NSRect){NSZeroPoint, area.size}];
        [self.pending drawIn:area];
        if (self.hoveredText) {
            NSRect rect = NSOffsetRect(self.hoveredText.textFrame, -area.origin.x, -area.origin.y);
            NSBezierPath *outline = [NSBezierPath bezierPathWithRect:NSInsetRect(rect, 0.5, 0.5)];
            [NSColor.whiteColor setStroke];
            [outline stroke];
            [outline setLineDash:(CGFloat[]){3, 3} count:2 phase:0];
            [NSColor.blackColor setStroke];
            [outline stroke];
        }
    } else {
        for (TCMark *mark in self.marks)
            [[self visibleMark:mark] drawIn:area];
    }
}

// Commit one gesture and refresh the visible selection.
- (void)commit:(TCMark *)mark {
    [self.marks addObject:mark];
    [self rebuild];
    self.changed();
}

// Find the frontmost visible annotation under the pointer.
- (TCMark *)textAt:(NSPoint)point {
    if (!NSPointInRect(point, self.area))
        return nil;
    for (TCMark *mark in self.marks.reverseObjectEnumerator) {
        TCMark *visible = [self visibleMark:mark];
        if (visible.kind == TCText && NSPointInRect(point, visible.textFrame))
            return visible;
    }
    return nil;
}

// Let the canvas take border presses while the field editor keeps text selection.
- (BOOL)fieldBorderAt:(NSPoint)point {
    if (!self.field)
        return NO;
    NSPoint p = [self.field.window convertPointFromScreen:point];
    return NSPointInRect(p, self.field.frame) && !NSPointInRect(p, NSInsetRect(self.field.frame, 3, 3)) &&
           !NSPointInRect(p, self.removeButton.frame);
}

// Invalidate the preview only when the pointer enters or leaves a text box.
- (void)hoverTextAt:(NSPoint)point {
    if (self.tool != TCText)
        return;
    BOOL border = [self fieldBorderAt:point];
    TCMark *mark = border ? nil : [self textAt:point];
    if (border || (mark && !NSPointInRect(point, NSInsetRect(mark.textFrame, 3, 3))))
        [NSCursor.openHandCursor set];
    else
        [(mark ? NSCursor.IBeamCursor : NSCursor.crosshairCursor) set];
    if (self.hoveredText != mark) {
        self.hoveredText = mark;
        self.changed();
    }
}

// Remove both native controls without adding a history entry.
- (void)removeField {
    _textDrag = TCTextStill;
    [self.field removeFromSuperview];
    [self.removeButton removeFromSuperview];
    self.field = nil;
    self.removeButton = nil;
    self.editedText = nil;
}

// Undo a pending text field or the last committed gesture.
- (void)undo {
    self.hoveredText = nil;
    if (self.field) {
        [self removeField];
    } else if (self.marks.count) {
        self.marks.lastObject.previousText.nextText = nil;
        [self.marks removeLastObject];
    }
    [self rebuild];
    self.pending = nil;
    self.changed();
}

// Save changed text and represent deletion with an empty, undoable revision.
- (BOOL)finishTextDeleting:(BOOL)deleting {
    NSTextField *field = self.field;
    if (!field)
        return NO;
    TCMark *previous = self.editedText;
    NSString *text = field.currentEditor ? [field.currentEditor.string copy] : field.stringValue;
    NSRect rect = [field.window convertRectToScreen:[field convertRect:field.bounds toView:nil]];
    [self removeField];
    if (text.length && (![previous.text isEqualToString:text] || previous.size != field.font.pointSize ||
                        ![previous.color isEqual:field.textColor] || !NSEqualRects(previous.textFrame, rect))) {
        TCMark *mark = [TCMark new];
        mark.kind = TCText;
        mark.crop = self.area;
        mark.size = field.font.pointSize;
        mark.color = field.textColor;
        mark.text = text;
        mark.rect = NSInsetRect(NSOffsetRect(rect, -self.area.origin.x, -self.area.origin.y), 3, 1);
        mark.previousText = previous;
        previous.nextText = mark;
        [self.marks addObject:mark];
        previous = mark;
    }
    if (previous && (deleting || !text.length)) {
        TCMark *mark = [TCMark new];
        mark.kind = TCText;
        mark.previousText = previous;
        previous.nextText = mark;
        [self.marks addObject:mark];
    }
    if (previous) {
        [self rebuild];
        self.changed();
    }
    return YES;
}

// Commit the field on copy, a tool switch or a click elsewhere.
- (BOOL)finishText { return [self finishTextDeleting:NO]; }

// Delete only the current text, leaving the selection and other marks intact.
- (void)deleteText:(NSButton *)sender { [self finishTextDeleting:YES]; }

// Keep the field's top edge fixed as it grows, and move the delete button with it.
- (void)placeText:(NSSize)size {
    NSTextField *field = self.field;
    NSRect room = NSIntersectionRect(self.area, field.window.frame);
    CGFloat w = MIN(NSWidth(room), size.width), h = MIN(NSHeight(room), size.height);
    CGFloat x = MAX(NSMinX(room), MIN(self.start.x, NSMaxX(room) - w));
    CGFloat y = MAX(NSMinY(room), MIN(self.start.y, NSMaxY(room)) - h);
    field.frame = [field.window convertRectFromScreen:NSMakeRect(x, y, w, h)];
    CGFloat side = 18, left = x + w + 1, top = y + h;
    if (left + side > NSMaxX(room)) {
        left = NSMaxX(room) - side;
        top = top + side <= NSMaxY(room) ? top + side : y;
    }
    NSRect button = NSMakeRect(left, MAX(NSMinY(room), top - side), side, side);
    self.removeButton.frame = [field.window convertRectFromScreen:button];
}

// Measure wrapped lines, including an empty last line after Return.
- (void)fitText {
    NSTextField *field = self.field;
    NSString *text = field.currentEditor ? field.currentEditor.string : field.stringValue;
    if (!text.length || [text hasSuffix:@"\n"])
        text = [text stringByAppendingString:@" "];
    NSRect room = NSIntersectionRect(self.area, field.window.frame);
    NSRect bounds = [text boundingRectWithSize:NSMakeSize(MAX(1, NSWidth(room) - 12), CGFLOAT_MAX)
        options:NSStringDrawingUsesLineFragmentOrigin | NSStringDrawingUsesFontLeading
        attributes:@{NSFontAttributeName:field.font} context:nil];
    CGFloat font = field.font.pointSize;
    [self placeText:NSMakeSize(MAX(5 * font, ceil(NSWidth(bounds))) + 12,
                               ceil(MAX(font * 1.45, NSHeight(bounds))) + 6)];
}

// Preserve the cursor offset from the top-left corner throughout the drag.
- (void)beginTextDrag:(NSPoint)point mode:(int)mode {
    NSRect rect = [self.field.window convertRectToScreen:self.field.frame];
    _textDragStart = self.start;
    _grab = NSMakePoint(point.x - NSMinX(rect), point.y - NSMaxY(rect));
    _textDrag = mode;
    [NSCursor.closedHandCursor set];
}

// Follow typing, paste and native text undo.
- (void)controlTextDidChange:(NSNotification *)notification { [self fitText]; }

// Start an annotation at a point inside the selection, local to the output image.
- (void)mouseDown:(NSPoint)point view:(NSView *)view {
    self.hoveredText = nil;
    if ([self fieldBorderAt:point]) {
        [self beginTextDrag:point mode:TCMoveField];
        return;
    }
    [self finishText];
    if (!NSPointInRect(point, self.area) || !self.tool)
        return;
    if (self.tool == TCText) {
        TCMark *mark = [self textAt:point];
        if (mark) {
            self.editedText = mark;
            self.color = mark.color;
            self.font = mark.size;
            if (self.bar)
                [self showOptions];
            [self rebuild];
            self.changed();
        }
        NSRect room = NSIntersectionRect(self.area, view.window.frame);
        CGFloat font = MIN(self.font, MAX(1, floor((room.size.height - 6) * 0.7)));
        CGFloat h = MIN(room.size.height, ceil(font * 1.45) + 6);
        self.start = mark ? NSMakePoint(NSMinX(mark.textFrame), NSMaxY(mark.textFrame)) :
            NSMakePoint(point.x, point.y + h / 2);
        self.field = [[NSTextField alloc] initWithFrame:NSZeroRect];
        self.field.delegate = self;
        self.field.font = [NSFont systemFontOfSize:font];
        self.field.textColor = self.color;
        self.field.stringValue = mark.text ?: @"";
        self.field.bezeled = NO;
        self.field.bordered = YES;
        self.field.drawsBackground = NO;
        self.field.focusRingType = NSFocusRingTypeNone;
        self.field.usesSingleLineMode = NO;
        [self.field.cell setWraps:YES];
        NSImage *icon = [NSImage imageWithSystemSymbolName:@"xmark.circle.fill"
            accessibilityDescription:TCLabel(@"删除文字", @"Delete text")];
        self.removeButton = [NSButton buttonWithImage:icon target:self action:@selector(deleteText:)];
        self.removeButton.bordered = NO;
        self.removeButton.contentTintColor = NSColor.systemRedColor;
        [view addSubview:self.field];
        [view addSubview:self.removeButton];
        [self fitText];
        [view.window makeFirstResponder:self.field];
        NSTextView *editor = (NSTextView *)self.field.currentEditor;
        editor.drawsBackground = NO;
        if (mark && !NSPointInRect(point, NSInsetRect(mark.textFrame, 3, 3)))
            [self beginTextDrag:point mode:TCMoveMark];
        else if (mark) {
            NSPoint click = [editor convertPoint:[view.window convertPointFromScreen:point] fromView:nil];
            editor.selectedRange = NSMakeRange([editor characterIndexForInsertionAtPoint:click], 0);
        }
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
    if (_textDrag) {
        self.start = NSMakePoint(point.x - _grab.x, point.y - _grab.y);
        [self placeText:self.field.frame.size];
        if (finished) {
            NSRect rect = [self.field.window convertRectToScreen:self.field.frame];
            self.start = NSMakePoint(NSMinX(rect), NSMaxY(rect));
            if (_textDrag == TCMoveMark)
                [self finishText];
            _textDrag = TCTextStill;
            [NSCursor.openHandCursor set];
        }
        return;
    }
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
        NSRect room = NSIntersectionRect(self.area, self.field.window.frame);
        CGFloat font = MIN(self.font, MAX(1, floor((room.size.height - 6) * 0.7)));
        self.field.font = [NSFont systemFontOfSize:font];
        [self fitText];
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

// Keep the button highlight, options and cursor in sync for both clicks and Escape.
- (void)selectTool:(TCTool)tool {
    if (self.hoveredText) {
        self.hoveredText = nil;
        self.changed();
    }
    [self finishText];
    self.tool = tool;
    NSStackView *row = (NSStackView *)self.bar.contentView;
    for (NSButton *b in row.arrangedSubviews)
        if ([b isKindOfClass:NSButton.class] && b.tag < TCUndo)
            b.contentTintColor = b.tag == self.tool ? NSColor.systemMintColor : NSColor.whiteColor;
    [self showOptions];
}

// Consume one editing layer before the selector can discard the crop.
- (BOOL)escape {
    if (self.pending) {
        self.pending = nil;
        self.changed();
    } else if (_textDrag == TCMoveMark) {
        [self undo];
    } else if (_textDrag == TCMoveField) {
        _textDrag = TCTextStill;
        self.start = _textDragStart;
        [self placeText:self.field.frame.size];
    } else if (self.tool) {
        [self selectTool:TCNone];
    } else {
        return NO;
    }
    return YES;
}

// Forward completion to the selector and keep tool changes inside this editing session.
- (void)press:(NSButton *)button {
    if (button.tag == TCUndo) {
        [self undo];
    } else if (button.tag >= TCCancel) {
        self.action(button.tag);
    } else {
        [self selectTool:self.tool == button.tag ? TCNone : button.tag];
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
    self.hoveredText = nil;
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
    [self removeField];
    [self.bar orderOut:nil];
    [self.options orderOut:nil];
}
@end
