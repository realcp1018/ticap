#pragma once
#import "ticap_i18n.h"

typedef NS_ENUM(NSInteger, TCAction) { TCShot = 1, TCRecord, TCToggle, TCSettings, TCQuit, TCDiscardRecording, TCToggleAudio };

// Read the shared build stamp or the release version from the application bundle.
static inline NSString *TCVersion(void) {
    return [NSBundle.mainBundle objectForInfoDictionaryKey:@"TiCapVersion"] ?: @"";
}
