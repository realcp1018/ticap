#pragma once
#import <Foundation/Foundation.h>

NSURL *TCRecordingURL(NSURL *folder, NSDate *date, NSError **error);
void TCDiscardIncompleteRecording(NSURL *file, BOOL cancelled);
NSArray<NSURL *> *TCExpiredRecordings(NSURL *folder, NSDate *cutoff);
void TCCleanRecordings(NSURL *folder, NSInteger days);
