#import "Editor.h"
#import "Desktop.h"
#import "TiCap.h"

@interface TCMark : NSObject
@property TCTool kind;
@property CGFloat size, grain;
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

// Sample the original crop before this stroke, including any revised earlier marks.
- (BOOL)sampleMosaic:(NSImage *)source {
    if (!source)
        return NO;
    self.pixels = TCBitmap(self.crop.size, 1 / self.grain, ^{
        NSGraphicsContext.currentContext.imageInterpolation = NSImageInterpolationHigh;
        [source drawInRect:(NSRect){NSZeroPoint, self.crop.size}];
    });
    return self.pixels != nil;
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
    } else if (self.kind == TCRectangle || self.kind == TCEllipse) {
        NSBezierPath *path = self.kind == TCEllipse ? [NSBezierPath bezierPathWithOvalInRect:self.rect] :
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

@interface TCEditor () <NSTextFieldDelegate, TCScreenshotToolsDelegate>
@property NSRect area;
@property NSPoint start;
@property(strong) NSImage *image;
@property(strong) NSArray<TCDisplay *> *displays;
@property(strong) NSMutableArray<TCMark *> *marks;
@property(strong) TCMark *pending;
@property(strong) TCMark *editedText, *hoveredText;
@property(strong) NSTextField *field;
@property(strong) NSButton *removeButton;
@end

enum { TCTextStill, TCMoveField, TCMoveMark };

@implementation TCEditor {
    TCScreenshotTools *_tools;
    int _textDrag;
    NSPoint _grab, _textDragStart;
    NSRect _textBox;
}

// Compose selected portions of every display at the highest participating scale.
- (instancetype)initWithArea:(NSRect)area displays:(NSArray<TCDisplay *> *)displays {
    if ((self = [super init])) {
        _displays = displays;
        _marks = [NSMutableArray array];
        _tools = [TCScreenshotTools new];
        _tools.delegate = self;
        [self resizeTo:area];
    }
    return self;
}

// Expose the active tool to the selector without duplicating the toolbar state.
- (TCTool)tool { return _tools.tool; }

// Create the floating panels only after the selected image is ready.
- (void)showTools { [_tools showForArea:self.area]; }

// Keep revisions at the original drawing position and omit deleted or actively edited text.
- (TCMark *)visibleMark:(TCMark *)mark {
    if (mark.previousText)
        return nil;
    while (mark.nextText)
        mark = mark.nextText;
    return mark == self.editedText || (mark.kind == TCText && !mark.text.length) ? nil : mark;
}

// Redraw from the frozen displays so undo cannot affect the original capture.
- (NSImage *)renderArea:(NSRect)area before:(TCMark *)stop {
    CGFloat scale = 1;
    for (TCDisplay *display in self.displays)
        if (NSIntersectsRect(display.frame, area))
            scale = MAX(scale, display.scale);
    return TCBitmap(area.size, scale, ^{
        NSRect bounds = {NSZeroPoint, area.size};
        [NSColor.blackColor setFill];
        NSRectFill(bounds);
        for (TCDisplay *display in self.displays) {
            if (NSIntersectsRect(display.frame, area))
                [display.image drawInRect:NSOffsetRect(display.frame, -area.origin.x, -area.origin.y)];
        }
        for (TCMark *mark in self.marks) {
            if (mark == stop)
                break;
            [[self visibleMark:mark] drawIn:area];
        }
    });
}

// Replay later mosaics in order when an earlier text changes, even outside the current crop.
- (void)rebuildAfterText:(TCMark *)text {
    if (text) {
        while (text.previousText)
            text = text.previousText;
        BOOL after = NO;
        for (TCMark *mark in self.marks) {
            if (mark == text)
                after = YES;
            if (!after || mark.kind != TCMosaic)
                continue;
            @autoreleasepool {
                if (![mark sampleMosaic:[self renderArea:mark.crop before:mark]]) {
                    self.image = nil;
                    return;
                }
            }
        }
    }
    self.image = [self renderArea:self.area before:nil];
}

// During a resize the canvas already shows the frozen desktop. Replay just the marks over it.
- (void)drawInArea:(NSRect)area window:(NSWindow *)window {
    if (NSEqualRects(area, self.area)) {
        [self.image drawInRect:(NSRect){NSZeroPoint, area.size}];
        [self.pending drawIn:area];
        // The native editor is clipped to one display. Mirror the rest on the adjacent canvases.
        if (self.field && window != self.field.window && NSIntersectsRect(window.frame, _textBox)) {
            NSRect rect = NSOffsetRect(_textBox, -area.origin.x, -area.origin.y);
            NSString *text = self.field.currentEditor.string ?: self.field.stringValue;
            [text drawInRect:NSInsetRect(rect, 3, 1) withAttributes:@{NSForegroundColorAttributeName:self.field.textColor,
                NSFontAttributeName:self.field.font}];
            [NSColor.lightGrayColor setStroke];
            [NSBezierPath strokeRect:NSInsetRect(rect, 0.5, 0.5)];
        }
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
    [_tools enableUndo:YES];
    [self rebuildAfterText:nil];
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
    NSPoint p = [self.removeButton.window convertPointFromScreen:point];
    return NSPointInRect(point, _textBox) && !NSPointInRect(point, NSInsetRect(_textBox, 3, 3)) &&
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

// Refresh just the mirrored parts of a moved, edited or dismissed field.
- (void)invalidateMirrors:(NSRect)rect {
    for (NSWindow *window in self.overlays)
        if (window != self.field.window && NSIntersectsRect(rect, window.frame))
            [window.contentView setNeedsDisplayInRect:[window convertRectFromScreen:rect]];
}

// Remove both native controls without adding a history entry.
- (void)removeField {
    if (!self.field)
        return;
    _textDrag = TCTextStill;
    [self invalidateMirrors:_textBox];
    _textBox = NSZeroRect;
    [self.field removeFromSuperview];
    [self.removeButton removeFromSuperview];
    self.field = nil;
    self.removeButton = nil;
    self.editedText = nil;
}

// Undo a pending text field or the last committed gesture.
- (void)undo {
    if (self.pending || (!self.field && !self.marks.count))
        return;
    self.hoveredText = nil;
    TCMark *text = self.field ? self.editedText : self.marks.lastObject.previousText;
    if (self.field) {
        [self removeField];
    } else if (self.marks.count) {
        self.marks.lastObject.previousText.nextText = nil;
        [self.marks removeLastObject];
    }
    [_tools enableUndo:self.marks.count != 0];
    [self rebuildAfterText:text];
    self.changed();
}

// Save changed text and represent deletion with an empty, undoable revision.
- (BOOL)finishTextDeleting:(BOOL)deleting {
    NSTextField *field = self.field;
    if (!field)
        return NO;
    TCMark *previous = self.editedText;
    TCMark *original = previous;
    NSString *text = field.currentEditor ? [field.currentEditor.string copy] : field.stringValue;
    NSRect rect = _textBox;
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
    [_tools enableUndo:self.marks.count != 0];
    if (previous) {
        [self rebuildAfterText:original];
        self.changed();
    }
    return YES;
}

// Commit the field on copy, a tool switch or a click elsewhere.
- (BOOL)finishText { return [self finishTextDeleting:NO]; }

// Delete only the current text, leaving the selection and other marks intact.
- (void)deleteText:(NSButton *)sender { [self finishTextDeleting:YES]; }

// Host a control on the display containing the largest part of its global frame.
- (NSWindow *)overlayForRect:(NSRect)rect {
    NSWindow *host = self.field.window;
    CGFloat best = 0;
    for (NSWindow *window in self.overlays) {
        NSRect part = NSIntersectionRect(rect, window.frame);
        CGFloat size = NSWidth(part) * NSHeight(part);
        if (size > best) {
            best = size;
            host = window;
        }
    }
    return host;
}

// Keep one native text editor and preserve its selection when a field crosses displays.
- (void)focusFieldIn:(NSWindow *)window click:(const NSPoint *)click {
    NSTextField *field = self.field;
    NSText *input = field.currentEditor;
    NSRange selection = input.selectedRange;
    if (field.window != window) {
        NSString *text = [input.string copy] ?: field.stringValue;
        [field.window makeFirstResponder:nil];
        field.stringValue = text;
        [window.contentView addSubview:field];
        field.frame = [window convertRectFromScreen:_textBox];
        self.changed();
    }
    [window makeKeyWindow];
    [window makeFirstResponder:field];
    NSTextView *editor = (NSTextView *)field.currentEditor;
    editor.drawsBackground = NO;
    if (click) {
        NSPoint p = [editor convertPoint:[window convertPointFromScreen:*click] fromView:nil];
        editor.selectedRange = NSMakeRange([editor characterIndexForInsertionAtPoint:p], 0);
    } else if (input)
        editor.selectedRange = selection;
}

// Keep the field's top edge fixed as it grows, and move the delete button with it.
- (void)placeText:(NSSize)size {
    NSTextField *field = self.field;
    NSRect room = self.area;
    CGFloat w = MIN(NSWidth(room), size.width), h = MIN(NSHeight(room), size.height);
    CGFloat x = MAX(NSMinX(room), MIN(self.start.x, NSMaxX(room) - w));
    CGFloat y = MAX(NSMinY(room), MIN(self.start.y, NSMaxY(room)) - h);
    NSRect previous = _textBox;
    _textBox = NSMakeRect(x, y, w, h);
    field.frame = [field.window convertRectFromScreen:_textBox];
    [self invalidateMirrors:NSUnionRect(previous, _textBox)];
    CGFloat side = 18, left = x + w + 1, top = y + h;
    if (left + side > NSMaxX(room)) {
        left = NSMaxX(room) - side;
        top = top + side <= NSMaxY(room) ? top + side : y;
    }
    NSRect button = NSMakeRect(left, MAX(NSMinY(room), top - side), side, side);
    NSWindow *host = [self overlayForRect:button];
    NSRect visible = NSIntersectionRect(room, host.frame);
    button.origin.x = MAX(NSMinX(visible), MIN(button.origin.x, NSMaxX(visible) - side));
    button.origin.y = MAX(NSMinY(visible), MIN(button.origin.y, NSMaxY(visible) - side));
    if (self.removeButton.window != host)
        [host.contentView addSubview:self.removeButton];
    self.removeButton.frame = [host convertRectFromScreen:button];
}

// Measure wrapped lines, including an empty last line after Return.
- (void)fitText {
    NSTextField *field = self.field;
    NSString *text = field.currentEditor ? field.currentEditor.string : field.stringValue;
    if (!text.length || [text hasSuffix:@"\n"])
        text = [text stringByAppendingString:@" "];
    NSRect bounds = [text boundingRectWithSize:NSMakeSize(MAX(1, NSWidth(self.area) - 12), CGFLOAT_MAX)
        options:NSStringDrawingUsesLineFragmentOrigin | NSStringDrawingUsesFontLeading
        attributes:@{NSFontAttributeName:field.font} context:nil];
    CGFloat font = field.font.pointSize;
    [self placeText:NSMakeSize(MAX(5 * font, ceil(NSWidth(bounds))) + 12,
                               ceil(MAX(font * 1.45, NSHeight(bounds))) + 6)];
}

// Preserve the cursor offset from the top-left corner throughout the drag.
- (void)beginTextDrag:(NSPoint)point mode:(int)mode {
    _textDragStart = self.start;
    _grab = NSMakePoint(point.x - NSMinX(_textBox), point.y - NSMaxY(_textBox));
    _textDrag = mode;
    [NSCursor.closedHandCursor set];
}

// Follow typing, paste and native text undo.
- (void)controlTextDidChange:(NSNotification *)notification {
    [_tools hideOptions];
    [self fitText];
}

// Start an annotation at a point inside the selection, local to the output image.
- (void)mouseDown:(NSPoint)point view:(NSView *)view {
    self.hoveredText = nil;
    if ([self fieldBorderAt:point]) {
        [self beginTextDrag:point mode:TCMoveField];
        return;
    }
    if (self.field && NSPointInRect(point, _textBox) && self.field.window != view.window) {
        [self focusFieldIn:view.window click:&point];
        return;
    }
    [self finishText];
    if (!self.image || !NSPointInRect(point, self.area) || !self.tool || self.tool == TCScroll)
        return;
    [_tools hideOptions];
    if (self.tool == TCText) {
        TCMark *mark = [self textAt:point];
        if (mark) {
            self.editedText = mark;
            [_tools setTextColor:mark.color size:mark.size];
            [self rebuildAfterText:mark];
            self.changed();
            if (!self.image)
                return;
        }
        NSRect room = self.area;
        CGFloat font = MIN(_tools.font, MAX(1, floor((room.size.height - 6) * 0.7)));
        CGFloat h = MIN(room.size.height, ceil(font * 1.45) + 6);
        self.start = mark ? NSMakePoint(NSMinX(mark.textFrame), NSMaxY(mark.textFrame)) :
            NSMakePoint(point.x, point.y + h / 2);
        self.field = [[NSTextField alloc] initWithFrame:NSZeroRect];
        self.field.delegate = self;
        self.field.font = [NSFont systemFontOfSize:font];
        self.field.textColor = _tools.color;
        self.field.stringValue = mark.text ?: @"";
        self.field.bezeled = NO;
        self.field.bordered = YES;
        self.field.drawsBackground = NO;
        self.field.focusRingType = NSFocusRingTypeNone;
        self.field.usesSingleLineMode = NO;
        [self.field.cell setWraps:YES];
        NSImage *icon = [NSImage imageWithSystemSymbolName:@"xmark.circle.fill"
            accessibilityDescription:UI(MAC_DELETE_TEXT)];
        self.removeButton = [NSButton buttonWithImage:icon target:self action:@selector(deleteText:)];
        self.removeButton.bordered = NO;
        self.removeButton.contentTintColor = NSColor.systemRedColor;
        [view addSubview:self.field];
        [_tools enableUndo:YES];
        [self fitText];
        BOOL moving = mark && !NSPointInRect(point, NSInsetRect(mark.textFrame, 3, 3));
        [self focusFieldIn:view.window click:mark && !moving ? &point : NULL];
        if (moving)
            [self beginTextDrag:point mode:TCMoveMark];
        return;
    }
    self.start = NSMakePoint(point.x - self.area.origin.x, point.y - self.area.origin.y);
    TCMark *mark = [TCMark new];
    mark.kind = self.tool;
    mark.crop = self.area;
    mark.size = self.tool == TCMosaic ? _tools.brush : _tools.line;
    mark.color = _tools.color;
    if (self.tool == TCMosaic) {
        mark.path = [NSBezierPath bezierPath];
        [mark.path moveToPoint:self.start];
        [mark.path relativeLineToPoint:NSMakePoint(0.01, 0)];
        mark.grain = _tools.grain;
        if (![mark sampleMosaic:self.image]) {
            self.image = nil;
            self.changed();
            return;
        }
    }
    self.pending = mark;
    if (mark.kind == TCMosaic)
        self.changed();
}

// Clip drags at the selection boundary and ignore empty outlines.
- (void)drag:(NSPoint)point shift:(BOOL)shift finished:(BOOL)finished {
    if (_textDrag) {
        self.start = NSMakePoint(point.x - _grab.x, point.y - _grab.y);
        [self placeText:self.field.frame.size];
        if (finished) {
            self.start = NSMakePoint(NSMinX(_textBox), NSMaxY(_textBox));
            if (_textDrag == TCMoveMark)
                [self finishText];
            else {
                NSWindow *host = [self overlayForRect:_textBox];
                if (host != self.field.window)
                    [self focusFieldIn:host click:NULL];
            }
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
    if (finished)
        [self finishStroke];
    else
        self.changed();
}

// Commit the preview on mouse-up or when Return confirms a stroke mid-drag.
- (void)finishStroke {
    TCMark *mark = self.pending;
    if (!mark)
        return;
    self.pending = nil;
    if (mark.path || !NSIsEmptyRect(mark.rect))
        [self commit:mark];
    else
        self.changed();
}

// Apply the selected style to the live field and the mosaic cursor.
- (void)toolOptionsChanged {
    if (self.field) {
        self.field.textColor = _tools.color;
        CGFloat font = MIN(_tools.font, MAX(1, floor((self.area.size.height - 6) * 0.7)));
        self.field.font = [NSFont systemFontOfSize:font];
        [self fitText];
    }
    self.brushChanged(self.tool == TCMosaic ? _tools.brush : 0);
}

// Commit any active text before changing tools or clearing the selection with Escape.
- (void)selectTool:(TCTool)tool {
    if (self.hoveredText) {
        self.hoveredText = nil;
        self.changed();
    }
    [self finishText];
    if (self.image)
        [_tools selectTool:tool];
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
    } else if (self.field) {
        [self selectTool:TCNone];
    } else {
        return NO;
    }
    return YES;
}

// Forward completion to the selector and keep tool changes inside this editing session.
- (void)pressTool:(TCTool)tool {
    if (tool == TCUndo) {
        [self undo];
    } else if (tool >= TCScroll) {
        if (tool == TCScroll) {
            if (self.marks.count || self.field || self.pending)
                return;
            [self selectTool:TCScroll];
        }
        self.action(tool);
    } else {
        [self selectTool:self.tool == tool ? TCNone : tool];
    }
}

// Finish live text in its original coordinates before the crop starts changing.
- (void)beginResize {
    self.hoveredText = nil;
    [self finishText];
    [_tools hide];
}

// Render at the highest scale of the displays included in the new crop.
- (void)resizeTo:(NSRect)area {
    if (!NSEqualRects(self.area, area)) {
        self.area = area;
        [self rebuildAfterText:nil];
    }
    [_tools positionForArea:area];
}

// Remove editor-only controls before returning to selection or copying the image.
- (void)close {
    if (self.tool == TCMosaic && self.brushChanged)
        self.brushChanged(0);
    [self removeField];
    [_tools hide];
}
@end
