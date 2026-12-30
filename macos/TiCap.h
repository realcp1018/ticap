#pragma once
#import <Foundation/Foundation.h>

typedef NS_ENUM(NSInteger, TCAction) { TCShot = 1, TCRecord, TCToggle, TCSettings, TCQuit, TCDiscardRecording };

// Use the app's preferred language for menus, controls and feedback.
static inline NSString *TCLabel(NSString *chinese, NSString *english) {
    NSString *language = [NSUserDefaults.standardUserDefaults stringForKey:@"Language"]
        ?: NSBundle.mainBundle.preferredLocalizations.firstObject;
    return [language hasPrefix:@"zh"] ? chinese : english;
}

// Read the shared build stamp or the release version from the application bundle.
static inline NSString *TCVersion(void) {
    return [NSBundle.mainBundle objectForInfoDictionaryKey:@"TiCapVersion"] ?: @"";
}
