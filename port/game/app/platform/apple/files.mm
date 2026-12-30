// The Mac's sound files, folders, preferences and file operations: AVAudioFile + AVAudioConverter, NSFileManager,
// NSUserDefaults, NSBundle, ditto (platform/platform.h).
#import <AVFoundation/AVFoundation.h>
#import <Foundation/Foundation.h>
#include <crt_externs.h>
#include <unistd.h>

#include <algorithm>

#include "platform/platform.h"

namespace plat {

// resampled by AVAudioConverter (band-limited: plain interpolation folded a recording's top octave back down as a
// rough hiss)
bool decode_sound(const std::string &path, double rate, std::vector<float> o[2]) {
    NSURL *url = [NSURL fileURLWithPath:@(path.c_str())];
    AVAudioFile *f = [[AVAudioFile alloc] initForReading:url error:nil];
    if (!f || f.length <= 0) return false;
    AVAudioFormat *in_fmt = f.processingFormat;
    // the whole file: one read can stop short of the end (a 48 kHz WAV came back 420 frames short), so it reads on
    // into the rest of the buffer until the file is done
    AVAudioPCMBuffer *buf = [[AVAudioPCMBuffer alloc] initWithPCMFormat:in_fmt frameCapacity:(AVAudioFrameCount)f.length];
    AVAudioPCMBuffer *part = [[AVAudioPCMBuffer alloc] initWithPCMFormat:in_fmt frameCapacity:(AVAudioFrameCount)f.length];
    const AVAudioChannelCount nch = in_fmt.channelCount;
    while (f.framePosition < f.length && buf.frameLength < buf.frameCapacity) {
        part.frameLength = 0;
        if (![f readIntoBuffer:part frameCount:buf.frameCapacity - buf.frameLength error:nil] || part.frameLength == 0) break;
        for (AVAudioChannelCount ch = 0; ch < nch; ++ch)
            std::copy(part.floatChannelData[ch], part.floatChannelData[ch] + part.frameLength, buf.floatChannelData[ch] + buf.frameLength);
        buf.frameLength += part.frameLength;
    }
    if (buf.frameLength == 0 || !buf.floatChannelData) return false;
    AVAudioFormat *out_fmt = [[AVAudioFormat alloc] initWithCommonFormat:AVAudioPCMFormatFloat32 sampleRate:rate channels:2 interleaved:NO];
    AVAudioConverter *cv = [[AVAudioConverter alloc] initFromFormat:in_fmt toFormat:out_fmt];
    if (!cv) return false;
    cv.sampleRateConverterQuality = AVAudioQualityMax;
    if (in_fmt.channelCount == 1) cv.channelMap = @[@0, @0];
    // The converter may hand its output back in pieces (HaveData: more to come), so it is called until it says
    // the stream has ended
    const AVAudioFrameCount cap = (AVAudioFrameCount)(buf.frameLength * rate / in_fmt.sampleRate) + 4096;
    AVAudioPCMBuffer *ob = [[AVAudioPCMBuffer alloc] initWithPCMFormat:out_fmt frameCapacity:cap];
    __block bool given = false;
    o[0].clear(); o[1].clear();
    for (int calls = 0; calls < 1 << 16; ++calls) {
        NSError *err = nil;
        ob.frameLength = 0;
        const AVAudioConverterOutputStatus st = [cv convertToBuffer:ob error:&err withInputFromBlock:^AVAudioBuffer *(AVAudioPacketCount, AVAudioConverterInputStatus *in_st) {
            if (given) { *in_st = AVAudioConverterInputStatus_EndOfStream; return nil; }
            given = true; *in_st = AVAudioConverterInputStatus_HaveData; return buf;
        }];
        if (st == AVAudioConverterOutputStatus_Error || err || !ob.floatChannelData) return false;
        for (int ch = 0; ch < 2; ++ch) o[ch].insert(o[ch].end(), ob.floatChannelData[ch], ob.floatChannelData[ch] + ob.frameLength);
        if (st == AVAudioConverterOutputStatus_EndOfStream || (st == AVAudioConverterOutputStatus_InputRanDry && ob.frameLength == 0)) break;
    }
    return !o[0].empty();
}

std::vector<std::string> list_dir(const std::string &dir) {
    std::vector<std::string> out;
    for (NSString *nm in [[[NSFileManager defaultManager] contentsOfDirectoryAtPath:@(dir.c_str()) error:nil]
             sortedArrayUsingSelector:@selector(compare:)])
        out.push_back(nm.UTF8String);
    return out;
}

std::string app_data_dir() {
    NSArray *a = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES);
    NSString *base = a.count ? a[0] : [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Application Support"];
    return [[base stringByAppendingPathComponent:@"SM64DS"] UTF8String];
}
std::string resources_dir() {
    NSString *res = [[NSBundle mainBundle] resourcePath];
    return res ? res.UTF8String : "";
}
std::string pref(const std::string &key) {
    NSString *s = [[NSUserDefaults standardUserDefaults] stringForKey:@(key.c_str())];
    return s ? s.UTF8String : "";
}
void set_pref(const std::string &key, const std::string &value) {
    [[NSUserDefaults standardUserDefaults] setObject:[NSString stringWithUTF8String:value.c_str()] forKey:@(key.c_str())];
}
bool pref_int(const std::string &key, int &value) {
    NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
    NSString *k = @(key.c_str());
    if (![d objectForKey:k]) return false;
    value = (int)[d integerForKey:k];
    return true;
}
void set_pref_int(const std::string &key, int value) {
    [[NSUserDefaults standardUserDefaults] setInteger:value forKey:@(key.c_str())];
}
std::string system_language() {   // (read at run time: the Mac the app runs on, not the one it was built on)
    NSString *l = [NSLocale preferredLanguages].firstObject;
    return l ? std::string(l.UTF8String) : std::string();
}
void set_env(const std::string &name, const std::string &value) { setenv(name.c_str(), value.c_str(), 1); }
char **env_vars() { return *_NSGetEnviron(); }
bool is_dir(const std::string &path) {
    BOOL d = NO;
    return [[NSFileManager defaultManager] fileExistsAtPath:@(path.c_str()) isDirectory:&d] && d;
}
bool make_dirs(const std::string &path) {
    return [[NSFileManager defaultManager] createDirectoryAtPath:@(path.c_str()) withIntermediateDirectories:YES attributes:nil error:nil];
}
bool remove_path(const std::string &path) { return [[NSFileManager defaultManager] removeItemAtPath:@(path.c_str()) error:nil]; }
bool copy_path(const std::string &from, const std::string &to) {
    return [[NSFileManager defaultManager] copyItemAtPath:@(from.c_str()) toPath:@(to.c_str()) error:nil];
}
bool move_path(const std::string &from, const std::string &to) {
    return [[NSFileManager defaultManager] moveItemAtPath:@(from.c_str()) toPath:@(to.c_str()) error:nil];
}
bool trash_path(const std::string &path) {
    return [[NSFileManager defaultManager] trashItemAtURL:[NSURL fileURLWithPath:@(path.c_str())] resultingItemURL:nil error:nil];
}
// a .zip: unpacked by macOS's own ditto (no shell)
Unzip unzip(const std::string &zip, const std::string &dir) {
    NSTask *t = [[NSTask alloc] init];
    t.executableURL = [NSURL fileURLWithPath:@"/usr/bin/ditto"];
    t.arguments = @[@"-x", @"-k", @(zip.c_str()), @(dir.c_str())];
    NSError *err = nil;
    if (![t launchAndReturnError:&err]) return Unzip::cannot_run;
    [t waitUntilExit];
    return t.terminationStatus != 0 ? Unzip::failed : Unzip::ok;
}
int process_id() { return (int)getpid(); }

}  // namespace plat
