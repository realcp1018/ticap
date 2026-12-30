#import <mach/mach.h>
#import "capture/Editor.h"
#import "capture/Recorder.m"
#include "check.h"

TCEditor *testEditor(BOOL copy);
static BOOL discard;

@interface TCSyntheticStream : NSObject
@end

@implementation TCSyntheticStream
// Accept the recorder's normal teardown without registering a real screen output.
- (BOOL)removeStreamOutput:(id<SCStreamOutput>)output type:(SCStreamOutputType)type error:(NSError **)error {
    CHECK(output && type == SCStreamOutputTypeScreen);
    return YES;
}

// Synthetic frames have no system capture session to stop.
- (void)stopCaptureWithCompletionHandler:(void (^)(NSError *))completion {
    if (completion)
        completion(nil);
}
@end

// Give the simulated callbacks a non-null stream identity without requesting screen access.
SCStream *testStream(void) { return (id)[TCSyntheticStream new]; }

@interface TCRecorder (SyntheticCapture)
- (void)enqueueFrame:(int)index;
@end

@implementation TCRecorder (SyntheticCapture)

// Drive the production stream callback, compositor, timer and MP4 writer without a display.
- (void)enqueueFrame:(int)index {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, index ? NSEC_PER_SEC / RECORDING_FPS : 0), _queue, ^{
        if (self->_closing)
            return;
        if (index == 4) {
            dispatch_async(dispatch_get_main_queue(), ^{
                if (discard)
                    [self cancel];
                [self stop];
            });
            return;
        }
        if (!index) {
            TCFeed *feed = [TCFeed new];
            feed.stream = testStream();
            feed.destination = (CGRect){CGPointZero, self->_size};
            [self->_feeds addObject:feed];
        }
        CVPixelBufferRef pixels = NULL;
        CHECK(CVPixelBufferCreate(NULL, 320, 180, kCVPixelFormatType_32BGRA, NULL, &pixels) == kCVReturnSuccess);
        CHECK(CVPixelBufferLockBaseAddress(pixels, 0) == kCVReturnSuccess);
        uint32_t *row = CVPixelBufferGetBaseAddress(pixels);
        for (int y = 0; y < 180; ++y) {
            for (int x = 0; x < 320; ++x)
                row[x] = (index & 1) ? 0xffffffff : 0xff000000;
            row += CVPixelBufferGetBytesPerRow(pixels) / sizeof(*row);
        }
        CHECK(CVPixelBufferUnlockBaseAddress(pixels, 0) == kCVReturnSuccess);
        CMVideoFormatDescriptionRef format = NULL;
        CHECK(CMVideoFormatDescriptionCreateForImageBuffer(NULL, pixels, &format) == noErr);
        CMSampleTimingInfo time = {CMTimeMake(1, RECORDING_FPS), CMTimeMake(index, RECORDING_FPS), kCMTimeInvalid};
        CMSampleBufferRef sample = NULL;
        CHECK(CMSampleBufferCreateReadyWithImageBuffer(NULL, pixels, format, &time, &sample) == noErr);
        [self stream:self->_feeds.firstObject.stream didOutputSampleBuffer:sample ofType:SCStreamOutputTypeScreen];
        CFRelease(sample);
        CFRelease(format);
        CVPixelBufferRelease(pixels);
        if (index)
            [self enqueueFrame:index + 1];
    });
}
@end

// Start counting frames only once the first one has reached the encoder.
static TCRecorder *recordOnce(NSURL *folder) {
    TCRecorder *recorder = [TCRecorder new];
    __weak TCRecorder *weakRecorder = recorder;
    __block BOOL started = NO, done = NO;
    recorder.started = ^{
        CHECK(!started && !done);
        started = YES;
        [weakRecorder enqueueFrame:1];
    };
    recorder.finished = ^(NSURL *file, NSError *error) {
        if (error)
            NSLog(@"%@", error);
        CHECK(started && !done && weakRecorder.stopping && !error);
        NSFileManager *files = NSFileManager.defaultManager;
        if (discard) {
            CHECK(!file && weakRecorder.cancelled);
            NSArray *outputs = [files contentsOfDirectoryAtPath:folder.path error:NULL];
            CHECK(outputs && !outputs.count);
        } else {
            CHECK(file && [files attributesOfItemAtPath:file.path error:NULL].fileSize > 0);
            CHECK([files removeItemAtURL:file error:NULL]);
        }
        done = YES;
    };
    [recorder start:@[] area:NSMakeRect(0, 0, 320, 180) folder:folder];
    [recorder enqueueFrame:0];
    while (!done)
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    CHECK(recorder.stopping);
    return recorder;
}

typedef struct {
    NSUInteger descriptors;
    uint64_t footprint;
} Resources;

// Measure live descriptors and the process footprint after draining temporary objects.
static Resources sample(int round) {
    NSArray *descriptors = [NSFileManager.defaultManager contentsOfDirectoryAtPath:@"/dev/fd" error:NULL];
    CHECK(descriptors);
    task_vm_info_data_t memory = {0};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    CHECK(task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&memory, &count) == KERN_SUCCESS);
    printf("round=%d descriptors=%lu footprint=%llu KiB\n", round, (unsigned long)descriptors.count,
           (unsigned long long)memory.phys_footprint / 1024);
    fflush(stdout);
    return (Resources){descriptors.count, memory.phys_footprint};
}

// Match the Windows warmup, sampling interval and optional extended run.
void testLeaks(BOOL recording) {
    const char *value = getenv("TICAP_LEAK_ROUNDS");
    CHECK(!value || !*value || !strcmp(value, "50") || !strcmp(value, "500"));
    int rounds = value && *value ? atoi(value) : 50;
    NSFileManager *files = NSFileManager.defaultManager;
    NSURL *folder = [files.temporaryDirectory URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
    if (recording)
        CHECK([files createDirectoryAtURL:folder withIntermediateDirectories:NO attributes:nil error:NULL]);
    Resources baseline = {0};
    NSHashTable *sessions = [NSHashTable weakObjectsHashTable];
    enum { warmup = 5, batch = 10 };
    for (int i = 1 - warmup; i <= rounds; ++i) {
        @autoreleasepool {
            if (recording) {
                discard = i == 1 - warmup;
                [sessions addObject:recordOnce(folder)];
            } else
                [sessions addObject:testEditor(i % 2 != 0)];
        }
        if (i < 0 || i % batch)
            continue;
        @autoreleasepool {
            if (recording)
                [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.15]];
            Resources current = sample(i);
            CHECK(!sessions.allObjects.count);
            if (!i)
                baseline = current;
            CHECK(current.descriptors < baseline.descriptors + (recording ? 16 : 4));
            CHECK(current.footprint < baseline.footprint + (recording ? 64 : 8) * 1024 * 1024);
        }
    }
    if (recording) {
        NSArray *outputs = [files contentsOfDirectoryAtPath:folder.path error:NULL];
        CHECK(outputs && !outputs.count);
        CHECK([files removeItemAtURL:folder error:NULL]);
    }
}
