#pragma once
#import <AppKit/AppKit.h>

@class TCHotkeys;

NSURL *TCMovieFolder(void);
BOOL TCRecordAudio(void);
BOOL TCCopyMovies(void);
NSInteger TCCleanupDays(void);

@interface TCPreferences : NSObject <NSWindowDelegate, NSTextFieldDelegate>
@property(readonly, getter=isActive) BOOL active;
- (instancetype)initWithHotkeys:(TCHotkeys *)hotkeys;
- (void)refreshLanguage;
- (void)show;
- (void)hide;
@end
