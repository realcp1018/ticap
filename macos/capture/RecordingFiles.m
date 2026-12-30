#import "RecordingFiles.h"

// Prepare a timestamped destination and avoid overwriting an existing recording.
NSURL *TCRecordingURL(NSURL *folder, NSDate *date, NSError **error) {
    if (![NSFileManager.defaultManager createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:error])
        return nil;
    NSDateFormatter *format = [NSDateFormatter new];
    format.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    format.dateFormat = @"'TiCap-'yyyyMMdd-HHmmss-SSS'.mp4'";
    NSURL *url = [folder URLByAppendingPathComponent:[format stringFromDate:date]];
    while ([NSFileManager.defaultManager fileExistsAtPath:url.path]) {
        date = [date dateByAddingTimeInterval:0.001];
        url = [folder URLByAppendingPathComponent:[format stringFromDate:date]];
    }
    return url;
}

// Remove canceled outputs and empty failed files, preserving any recoverable movie.
void TCDiscardIncompleteRecording(NSURL *file, BOOL cancelled) {
    NSFileManager *files = NSFileManager.defaultManager;
    NSDictionary *info = [files attributesOfItemAtPath:file.path error:NULL];
    if ([info.fileType isEqual:NSFileTypeRegular] && (cancelled || !info.fileSize))
        [files removeItemAtURL:file error:NULL];
}

// Only consider writable timestamped TiCap movies directly inside the selected folder.
NSArray<NSURL *> *TCExpiredRecordings(NSURL *folder, NSDate *cutoff) {
    NSFileManager *files = NSFileManager.defaultManager;
    // attributesOfItemAtPath does not follow the final symlink, for either folders or movies.
    if (![[files attributesOfItemAtPath:folder.path error:NULL].fileType isEqual:NSFileTypeDirectory])
        return @[];
    NSArray *entries = [files contentsOfDirectoryAtURL:folder includingPropertiesForKeys:@[]
        options:NSDirectoryEnumerationSkipsHiddenFiles error:NULL];
    NSPredicate *name = [NSPredicate predicateWithFormat:@"SELF MATCHES %@", @"TiCap-[0-9]{8}-[0-9]{6}-[0-9]{3}[.]mp4"];
    NSMutableArray *expired = [NSMutableArray array];
    for (NSURL *file in entries) {
        if (![name evaluateWithObject:file.lastPathComponent])
            continue;
        NSDictionary *info = [files attributesOfItemAtPath:file.path error:NULL];
        if ([info.fileType isEqual:NSFileTypeRegular] && (info.filePosixPermissions & 0222) &&
            !info.fileIsImmutable && !info.fileIsAppendOnly && [info.fileModificationDate compare:cutoff] == NSOrderedAscending &&
            [files isWritableFileAtPath:file.path])
            [expired addObject:file];
    }
    return expired;
}

// Move expired clips to Trash off the UI thread using the startup settings.
void TCCleanRecordings(NSURL *folder, NSInteger days) {
    NSDate *cutoff = [NSDate dateWithTimeIntervalSinceNow:-days * 86400];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        for (NSURL *file in TCExpiredRecordings(folder, cutoff))
            [NSFileManager.defaultManager trashItemAtURL:file resultingItemURL:NULL error:NULL];
    });
}
