#import "Recorder.h"
#import "Desktop.h"
#import "RecordingFiles.h"
#import "TiCap.h"
#include "../../common/recording.h"
#include "../../common/recording_audio.h"
#import <AVFoundation/AVFoundation.h>
#import <CoreImage/CoreImage.h>
#import <QuartzCore/QuartzCore.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

// Only displays contributing pixels to the recording can invalidate its geometry.
static NSDictionary *recordingDisplays(NSRect area) {
    NSMutableDictionary *layout = [NSMutableDictionary dictionary];
    for (NSScreen *screen in NSScreen.screens) {
        if (NSIntersectsRect(area, screen.frame))
            layout[screen.deviceDescription[@"NSScreenNumber"]] = @[[NSValue valueWithRect:screen.frame],
                                                                   @(screen.backingScaleFactor)];
    }
    return layout;
}

// Fit the highest intersecting display scale into an even 1080p frame.
CGSize TCRecordingSize(NSArray<TCDisplay *> *displays, NSRect area) {
    CGFloat scale = 1;
    for (TCDisplay *display in displays)
        if (NSIntersectsRect(display.frame, area))
            scale = MAX(scale, display.scale);
    RecordingSize size = recordingFrameSize(area.size.width, area.size.height, scale);
    return CGSizeMake(size.width, size.height);
}

@interface TCFeed : NSObject
@property(strong) SCStream *stream;
@property(strong) CIImage *latest;
@property CGRect destination;
@end
@implementation TCFeed
@end

@interface TCRecorder () <SCStreamDelegate, SCStreamOutput, AVCaptureAudioDataOutputSampleBufferDelegate>
// The main thread advances this on each click, including a quick mute and unmute.
@property(atomic) NSUInteger audioRequest;
@end

@implementation TCRecorder {
    NSRect _area;
    NSDictionary *_layout;
    dispatch_queue_t _queue, _micQueue;
    dispatch_source_t _timer;
    NSMutableArray<TCFeed *> *_feeds;
    AVAssetWriter *_writer;
    AVAssetWriterInput *_input;
    AVAssetWriterInput *_audioInput;
    SCStreamConfiguration *_audioConfig;
    AVCaptureSession *_microphone;
    CMAudioFormatDescriptionRef _pcm;
    RecordingMix _mix;
    BOOL _audioEnabled, _waitingForMic, _waitingForSystem;
    AVAssetWriterInputPixelBufferAdaptor *_buffers;
    CIContext *_context;
    CGSize _size;
    CFTimeInterval _startTime;
    BOOL _closing, _hasFrames, _startedWriting;
}

// Keep the reason for stopping fixed once the app has requested a stop.
- (BOOL)checkDisplays {
    if (!_stopping)
        _displayChanged = ![_layout isEqual:recordingDisplays(_area)];
    return _displayChanged;
}

// Deliver closed files only. Never put an empty or still-open MP4 on the clipboard.
- (void)deliver:(NSError *)error {
    NSURL *url = _writer.status == AVAssetWriterStatusCompleted ? _writer.outputURL : nil;
    if (!url && _startedWriting)
        TCDiscardIncompleteRecording(_writer.outputURL, _writer.status == AVAssetWriterStatusCancelled && !error);
    dispatch_async(dispatch_get_main_queue(), ^{
        if (self.cancelled && self->_startedWriting) {
            NSURL *output = self->_writer.outputURL;
            TCDiscardIncompleteRecording(output, YES);
            NSError *failure = [NSFileManager.defaultManager fileExistsAtPath:output.path] ?
                TCError(UI(RECORDING_DELETE_FAILED)) : nil;
            self.finished(nil, failure);
            return;
        }
        // ScreenCaptureKit can report the disconnect before AppKit posts the layout change.
        BOOL disconnected = [error.domain isEqualToString:SCStreamErrorDomain] && [self checkDisplays];
        self.finished(url, disconnected ? nil : error);
    });
}

// Keep a working source if the other is unavailable and report the actual state.
- (void)checkAudio:(NSUInteger)request {
    if (_closing || !_audioEnabled || _waitingForMic || _waitingForSystem || request != self.audioRequest)
        return;
    BOOL system = _audioConfig.capturesAudio, mic = _microphone.running;
    if (system && mic)
        return;
    _audioEnabled = system || mic;
    NSString *message = system ? UI(AUDIO_MIC_UNAVAILABLE) : mic ? UI(AUDIO_SYSTEM_UNAVAILABLE) : UI(AUDIO_UNAVAILABLE);
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!self.stopping && request == self.audioRequest && self.audioIssue)
            self.audioIssue(message, system || mic);
    });
}

// Detach old samples immediately and serialize blocking device operations away from video.
- (void)updateMicrophone:(NSUInteger)request {
    if (!_closing && request != self.audioRequest)
        return;
    AVCaptureSession *previous = _microphone;
    _microphone = nil;
    if (previous)
        dispatch_async(_micQueue, ^{ [previous stopRunning]; });
    _waitingForMic = !_closing && _audioEnabled;
    if (!_waitingForMic)
        return;
    AVAuthorizationStatus permission = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio];
    if (permission == AVAuthorizationStatusNotDetermined) {
        __weak TCRecorder *weakSelf = self;
        [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio completionHandler:^(BOOL granted) {
            TCRecorder *recorder = weakSelf;
            if (!recorder)
                return;
            dispatch_async(recorder->_queue, ^{
                if (recorder->_closing || request != recorder.audioRequest)
                    return;
                if (granted)
                    [recorder updateMicrophone:request];
                else {
                    recorder->_waitingForMic = NO;
                    [recorder checkAudio:request];
                }
            });
        }];
        return;
    }
    if (permission != AVAuthorizationStatusAuthorized) {
        _waitingForMic = NO;
        [self checkAudio:request];
        return;
    }
    if (!_micQueue)
        _micQueue = dispatch_queue_create("app.ticap.microphone", DISPATCH_QUEUE_SERIAL);
    AVCaptureSession *session = [AVCaptureSession new];
    _microphone = session;
    dispatch_async(_micQueue, ^{
        if (request != self.audioRequest)
            return;
        AVCaptureDevice *device = [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeAudio];
        AVCaptureDeviceInput *input = device ? [AVCaptureDeviceInput deviceInputWithDevice:device error:nil] : nil;
        if (input && [session canAddInput:input]) {
            [session addInput:input];
            AVCaptureAudioDataOutput *output = [AVCaptureAudioDataOutput new];
            output.audioSettings = @{AVFormatIDKey:@(kAudioFormatLinearPCM), AVSampleRateKey:@(AUDIO_RATE),
                AVNumberOfChannelsKey:@1, AVLinearPCMBitDepthKey:@32, AVLinearPCMIsFloatKey:@YES};
            if ([session canAddOutput:output] && request == self.audioRequest) {
                [output setSampleBufferDelegate:self queue:self->_queue];
                [session addOutput:output];
                [session startRunning];
            }
        }
        dispatch_async(self->_queue, ^{
            if (session != self->_microphone)
                return;
            self->_waitingForMic = NO;
            [self checkAudio:request];
        });
    });
}

// Switch only the current recording, leaving the saved preference alone.
- (void)setAudioEnabled:(BOOL)enabled {
    NSUInteger request = ++self.audioRequest;
    dispatch_async(_queue, ^{
        if (self->_closing || request != self.audioRequest)
            return;
        self->_audioEnabled = enabled;
        SCStreamConfiguration *config = self->_audioConfig;
        self->_waitingForSystem = enabled && config != nil;
        if (config) {
            config.capturesAudio = enabled;
            [self->_feeds.firstObject.stream updateConfiguration:config completionHandler:^(NSError *error) {
                dispatch_async(self->_queue, ^{
                    if (self->_closing || request != self.audioRequest)
                        return;
                    self->_waitingForSystem = NO;
                    if (error)
                        config.capturesAudio = NO;
                    [self checkAudio:request];
                });
            }];
        }
        [self updateMicrophone:request];
    });
}

// Mix the float buffers from both capture APIs relative to the first video frame.
- (void)mixAudio:(CMSampleBufferRef)sample clock:(CMClockRef)clock {
    if (!_audioEnabled || !_timer || _closing)
        return;
    CMTime time = CMSampleBufferGetPresentationTimeStamp(sample);
    if (clock)
        time = CMSyncConvertTime(time, clock, CMClockGetHostTimeClock());
    const AudioStreamBasicDescription *format =
        CMAudioFormatDescriptionGetStreamBasicDescription(CMSampleBufferGetFormatDescription(sample));
    if (!CMTIME_IS_NUMERIC(time) || !format || format->mSampleRate != AUDIO_RATE ||
        !(format->mFormatFlags & kAudioFormatFlagIsFloat) || format->mBitsPerChannel != 32)
        return;
    struct { UInt32 count; AudioBuffer buffers[2]; } list = {0};
    CMBlockBufferRef block = NULL;
    if (CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(sample, NULL, (AudioBufferList *)&list,
            sizeof(list), NULL, NULL, 0, &block) != noErr)
        return;
    float *left = list.buffers[0].mData;
    int stride = list.buffers[0].mNumberChannels;
    float *right = list.count == 2 ? list.buffers[1].mData : stride == 2 ? left + 1 : left;
    int64_t first = llround((CMTimeGetSeconds(time) - _startTime) * AUDIO_RATE);
    mixRecordingAudio(&_mix, first, (int)CMSampleBufferGetNumSamples(sample), left, right, stride);
    CFRelease(block);
}

// Ignore callbacks from a microphone that was muted or replaced.
- (void)captureOutput:(AVCaptureOutput *)output didOutputSampleBuffer:(CMSampleBufferRef)sample
        fromConnection:(AVCaptureConnection *)connection {
    if (!_waitingForMic && output == _microphone.outputs.firstObject)
        [self mixAudio:sample clock:_microphone.synchronizationClock];
}

// Hand the writer an owned PCM buffer and keep exact sample times across mute intervals.
- (BOOL)writeAudioUntil:(int64_t)end {
    while (_mix.written < end && _audioInput.readyForMoreMediaData) {
        int frames = recordingAudioBlock(&_mix, end);
        int16_t (*pcm)[2] = _mix.pcm + _mix.written % AUDIO_CAPACITY;
        size_t length = frames * sizeof(*pcm);
        CMBlockBufferRef data = NULL;
        if (CMBlockBufferCreateWithMemoryBlock(NULL, NULL, length, NULL, NULL, 0, length,
                kCMBlockBufferAssureMemoryNowFlag, &data) != noErr)
            return NO;
        CMSampleBufferRef sample = NULL;
        BOOL ok = CMBlockBufferReplaceDataBytes(pcm, data, 0, length) == noErr &&
            CMAudioSampleBufferCreateReadyWithPacketDescriptions(NULL, data, _pcm, frames,
                CMTimeMake(_mix.written, AUDIO_RATE), NULL, &sample) == noErr &&
            [_audioInput appendSampleBuffer:sample];
        if (sample)
            CFRelease(sample);
        CFRelease(data);
        if (!ok)
            return NO;
        memset(pcm, 0, length);
        _mix.written += frames;
    }
    return YES;
}

// Serialize shutdown with frame submission, including a stop during startup.
- (void)finish:(NSError *)problem {
    if (_closing)
        return;
    _closing = YES;
    CMTime end = CMTimeMakeWithSeconds(MAX(CACurrentMediaTime() - _startTime, 1.0 / RECORDING_FPS), AUDIO_RATE);
    if (_timer) {
        dispatch_source_cancel(_timer);
        _timer = nil;
    }
    [self updateMicrophone:self.audioRequest];
    if (_audioConfig)
        [_feeds.firstObject.stream removeStreamOutput:self type:SCStreamOutputTypeAudio error:nil];
    for (TCFeed *feed in _feeds) {
        [feed.stream removeStreamOutput:self type:SCStreamOutputTypeScreen error:nil];
        [feed.stream stopCaptureWithCompletionHandler:nil];
    }
    [_feeds removeAllObjects];
    if (_hasFrames && _writer.status == AVAssetWriterStatusWriting && ![self writeAudioUntil:end.value])
        problem = problem ?: TCError(UI(MAC_ENCODING_FAILED));
    if (_pcm)
        CFRelease(_pcm);
    if (!_hasFrames || _writer.status != AVAssetWriterStatusWriting) {
        NSError *error = problem ?: _writer.error;
        if (_writer.status == AVAssetWriterStatusWriting)
            [_writer cancelWriting];
        [self deliver:error];
        return;
    }
    [_writer endSessionAtSourceTime:end];
    [_input markAsFinished];
    [_audioInput markAsFinished];
    [_writer finishWritingWithCompletionHandler:^{ [self deliver:self->_writer.error ?: problem]; }];
}

// Use a common wall clock for all displays and skip frames under encoder back pressure.
- (void)writeFrame {
    if (_closing)
        return;
    if (_writer.status != AVAssetWriterStatusWriting) {
        [self finish:_writer.error];
        return;
    }
    if (![self writeAudioUntil:(int64_t)((CACurrentMediaTime() - _startTime) * AUDIO_RATE) - AUDIO_DELAY]) {
        [self finish:_writer.error ?: TCError(UI(MAC_ENCODING_FAILED))];
        return;
    }
    if (!_input.readyForMoreMediaData)
        return;
    @autoreleasepool {
        CGRect frame = (CGRect){CGPointZero, _size};
        CIImage *image = [[CIImage imageWithColor:CIColor.blackColor] imageByCroppingToRect:frame];
        for (TCFeed *feed in _feeds)
            image = [feed.latest imageByCompositingOverImage:image];
        CVPixelBufferRef pixels = NULL;
        CVPixelBufferPoolRef pool = _buffers.pixelBufferPool;
        if (!pool || CVPixelBufferPoolCreatePixelBuffer(NULL, pool, &pixels) != kCVReturnSuccess) {
            [self finish:TCError(UI(MAC_FRAME_ALLOCATION_FAILED))];
            return;
        }
        [_context render:image toCVPixelBuffer:pixels];
        CMTime time = _hasFrames ? CMTimeMakeWithSeconds(CACurrentMediaTime() - _startTime, 600) : kCMTimeZero;
        BOOL ok = [_buffers appendPixelBuffer:pixels withPresentationTime:time];
        CVPixelBufferRelease(pixels);
        if (!ok) {
            [self finish:_writer.error ?: TCError(UI(MAC_ENCODING_FAILED))];
            return;
        }
        if (!_hasFrames) {
            _hasFrames = YES;
            dispatch_async(dispatch_get_main_queue(), ^{ self.started(); });
        }
    }
}

// Retain only the latest complete buffer per stream, including on a static desktop.
- (void)stream:(SCStream *)stream didOutputSampleBuffer:(CMSampleBufferRef)sample ofType:(SCStreamOutputType)type {
    if (_closing || !CMSampleBufferIsValid(sample))
        return;
    if (type == SCStreamOutputTypeAudio) {
        [self mixAudio:sample clock:NULL];
        return;
    }
    if (type != SCStreamOutputTypeScreen)
        return;
    NSArray *attachments = (__bridge NSArray *)CMSampleBufferGetSampleAttachmentsArray(sample, false);
    NSNumber *status = attachments.firstObject[SCStreamFrameInfoStatus];
    CVPixelBufferRef pixels = CMSampleBufferGetImageBuffer(sample);
    if (!pixels || (status && status.integerValue != SCFrameStatusComplete && status.integerValue != SCFrameStatusStarted))
        return;
    BOOL ready = YES;
    for (TCFeed *feed in _feeds) {
        if (feed.stream == stream) {
            CIImage *frame = [CIImage imageWithCVPixelBuffer:pixels];
            CGRect dest = feed.destination;
            CGAffineTransform map = CGAffineTransformMake(dest.size.width / frame.extent.size.width, 0,
                0, dest.size.height / frame.extent.size.height, dest.origin.x, dest.origin.y);
            feed.latest = [[frame imageByApplyingTransform:map] imageByCroppingToRect:dest];
        }
        ready &= feed.latest != nil;
    }
    if (ready && !_timer) {
        _startTime = CACurrentMediaTime();
        [_writer startSessionAtSourceTime:kCMTimeZero];
        _timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, _queue);
        dispatch_source_set_timer(_timer, DISPATCH_TIME_NOW, NSEC_PER_SEC / RECORDING_FPS, NSEC_PER_MSEC);
        __weak TCRecorder *weakSelf = self;
        dispatch_source_set_event_handler(_timer, ^{ [weakSelf writeFrame]; });
        dispatch_resume(_timer);
    }
}

// Finalize usable frames if macOS interrupts a stream.
- (void)stream:(SCStream *)stream didStopWithError:(NSError *)error {
    dispatch_async(_queue, ^{ [self finish:error]; });
}

// Finalize a Control Center stop without changing the app's main-thread stop state.
- (void)userDidStopStream:(SCStream *)stream {
    dispatch_async(_queue, ^{ [self finish:nil]; });
}

// Set up a local H.264 writer with an even frame size and a reusable BGRA pool.
- (BOOL)openFolder:(NSURL *)folder error:(NSError **)error {
    NSURL *url = TCRecordingURL(folder, NSDate.date, error);
    if (!url)
        return NO;
    _writer = [AVAssetWriter assetWriterWithURL:url fileType:AVFileTypeMPEG4 error:error];
    if (!_writer)
        return NO;
    unsigned width = (unsigned)_size.width, height = (unsigned)_size.height;
    NSDictionary *settings = @{AVVideoCodecKey:AVVideoCodecTypeH264,
        AVVideoWidthKey:@(width), AVVideoHeightKey:@(height),
        AVVideoCompressionPropertiesKey:@{AVVideoAverageBitRateKey:@(recordingBitrate(width, height)),
                                           AVVideoExpectedSourceFrameRateKey:@(RECORDING_FPS)}};
    _input = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:settings];
    _input.expectsMediaDataInRealTime = YES;
    if (![_writer canAddInput:_input])
        return NO;
    [_writer addInput:_input];
    NSDictionary *audio = @{AVFormatIDKey:@(kAudioFormatMPEG4AAC), AVSampleRateKey:@(AUDIO_RATE),
        AVNumberOfChannelsKey:@2, AVEncoderBitRateKey:@128000};
    _audioInput = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeAudio outputSettings:audio];
    _audioInput.expectsMediaDataInRealTime = YES;
    AudioStreamBasicDescription pcm = {AUDIO_RATE, kAudioFormatLinearPCM,
        kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked, 4, 1, 4, 2, 16, 0};
    if (![_writer canAddInput:_audioInput] ||
        CMAudioFormatDescriptionCreate(NULL, &pcm, 0, NULL, 0, NULL, NULL, &_pcm) != noErr)
        return NO;
    [_writer addInput:_audioInput];
    NSDictionary *attributes = @{(id)kCVPixelBufferPixelFormatTypeKey:@(kCVPixelFormatType_32BGRA),
        (id)kCVPixelBufferWidthKey:@((int)_size.width), (id)kCVPixelBufferHeightKey:@((int)_size.height),
        (id)kCVPixelBufferIOSurfacePropertiesKey:@{}};
    _buffers = [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:_input
        sourcePixelBufferAttributes:attributes];
    _context = [CIContext contextWithOptions:@{kCIContextCacheIntermediates:@NO}];
    _startedWriting = [_writer startWriting];
    return _startedWriting;
}

// Convert bottom-left AppKit coordinates to top-left display points for ScreenCaptureKit.
- (BOOL)addDisplay:(TCDisplay *)display area:(NSRect)area error:(NSError **)error {
    NSRect part = NSIntersectionRect(area, display.frame);
    if (NSIsEmptyRect(part))
        return YES;
    CGFloat sx = _size.width / area.size.width, sy = _size.height / area.size.height;
    CGFloat x = round((NSMinX(part) - NSMinX(area)) * sx), y = round((NSMinY(part) - NSMinY(area)) * sy);
    CGFloat w = round((NSMaxX(part) - NSMinX(area)) * sx) - x;
    CGFloat h = round((NSMaxY(part) - NSMinY(area)) * sy) - y;
    if (w < 1 || h < 1)
        return YES;
    SCStreamConfiguration *config = [SCStreamConfiguration new];
    config.sourceRect = CGRectMake(NSMinX(part) - NSMinX(display.frame), NSMaxY(display.frame) - NSMaxY(part),
                                   part.size.width, part.size.height);
    config.width = MAX(2, (int)w);
    config.height = MAX(2, (int)h);
    config.minimumFrameInterval = CMTimeMake(1, RECORDING_FPS);
    config.showsCursor = YES;
    // Capture the system mix once, even if the selection spans several displays.
    config.capturesAudio = !_feeds.count && _audioEnabled;
    config.sampleRate = AUDIO_RATE;
    config.channelCount = 2;
    config.scalesToFit = YES;
    config.preservesAspectRatio = NO;
    config.queueDepth = 3;
    config.pixelFormat = kCVPixelFormatType_32BGRA;
    TCFeed *feed = [TCFeed new];
    feed.destination = CGRectMake(x, y, w, h);
    feed.stream = [[SCStream alloc] initWithFilter:display.filter configuration:config delegate:self];
    if (![feed.stream addStreamOutput:self type:SCStreamOutputTypeScreen sampleHandlerQueue:_queue error:error])
        return NO;
    if (!_feeds.count && [feed.stream addStreamOutput:self type:SCStreamOutputTypeAudio sampleHandlerQueue:_queue error:nil])
        _audioConfig = config;
    [_feeds addObject:feed];
    return YES;
}

// Compose all selected displays into one MP4, limited to 1080p like Windows.
- (void)start:(NSArray<TCDisplay *> *)displays area:(NSRect)area folder:(NSURL *)folder audio:(BOOL)audio {
    _area = area;
    _audioEnabled = audio;
    NSUInteger request = self.audioRequest;
    _layout = recordingDisplays(area);
    _size = TCRecordingSize(displays, area);
    _queue = dispatch_queue_create("app.ticap.recording", DISPATCH_QUEUE_SERIAL);
    _feeds = [NSMutableArray array];
    dispatch_async(_queue, ^{
        NSError *error = nil;
        if (self->_size.width == 0 || ![self openFolder:folder error:&error]) {
            [self finish:error ?: self->_writer.error ?: TCError(UI(MAC_MOVIE_CREATION_FAILED))];
            return;
        }
        for (TCDisplay *display in displays) {
            if (![self addDisplay:display area:area error:&error]) {
                [self finish:error ?: TCError(UI(MAC_CAPTURE_INIT_FAILED))];
                return;
            }
        }
        if (audio)
            [self updateMicrophone:request];
        for (TCFeed *feed in self->_feeds) {
            [feed.stream startCaptureWithCompletionHandler:^(NSError *problem) {
                dispatch_async(self->_queue, ^{
                    if (problem)
                        [self finish:problem];
                    else if (self->_closing)
                        [feed.stream stopCaptureWithCompletionHandler:nil];
                });
            }];
        }
        __weak TCRecorder *weakSelf = self;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 8 * NSEC_PER_SEC), self->_queue, ^{
            TCRecorder *recorder = weakSelf;
            if (recorder && !recorder->_hasFrames)
                [recorder finish:TCError(UI(MAC_NO_FRAMES))];
        });
    });
}

// Finalization runs on the same queue as the encoder.
- (void)stop {
    if (_stopping)
        return;
    _stopping = YES;
    self.audioRequest++;
    dispatch_async(_queue, ^{ [self finish:nil]; });
}

// Decide on the main thread whether to discard the file once the encoder closes it.
- (void)cancel {
    if (!_stopping) {
        _cancelled = YES;
        [self stop];
    }
}
@end
