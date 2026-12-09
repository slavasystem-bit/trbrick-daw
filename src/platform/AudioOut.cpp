// Sound output straight to CoreAudio, see AudioOut.h. The HAL output unit on the Mac, an empty shell elsewhere.
#include "platform/AudioOut.h"

#ifdef __APPLE__
#include <AudioToolbox/AudioToolbox.h>
#include <AudioUnit/AudioUnit.h>
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <algorithm>
#include <atomic>
#include <vector>

namespace t8::audioout {

namespace {
// kAudioObjectPropertyElementMain is macOS 12+ (its old name is deprecated): both are 0.
constexpr AudioObjectPropertyElement kElementMain = 0;
// The engine's buffers are sized for 4096 frames (AudioEngine::Init): a bigger request is rendered in pieces.
constexpr UInt32 kMaxPiece = 4096;

AudioObjectPropertyAddress Addr(AudioObjectPropertySelector sel, AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal) {
    AudioObjectPropertyAddress a;
    a.mSelector = sel; a.mScope = scope; a.mElement = kElementMain;
    return a;
}

bool HasOutputChannels(AudioDeviceID dev) {
    const AudioObjectPropertyAddress a = Addr(kAudioDevicePropertyStreamConfiguration, kAudioDevicePropertyScopeOutput);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(dev, &a, 0, nullptr, &size) != noErr || size < sizeof(AudioBufferList)) return false;
    std::vector<uint8_t> mem(size);
    AudioBufferList* list = reinterpret_cast<AudioBufferList*>(mem.data());
    if (AudioObjectGetPropertyData(dev, &a, 0, nullptr, &size, list) != noErr) return false;
    UInt32 ch = 0;
    for (UInt32 i = 0; i < list->mNumberBuffers; ++i) ch += list->mBuffers[i].mNumberChannels;
    return ch > 0;
}

// The name the way SDL lists it (its output names are what Settings > Audio saves): UTF-8, trailing spaces cut.
std::string OutputName(AudioDeviceID dev) {
    const AudioObjectPropertyAddress a = Addr(kAudioObjectPropertyName, kAudioDevicePropertyScopeOutput);
    CFStringRef s = nullptr;
    UInt32 size = sizeof s;
    if (AudioObjectGetPropertyData(dev, &a, 0, nullptr, &size, &s) != noErr || !s) return std::string();
    char buf[512] = {0};
    if (!CFStringGetCString(s, buf, sizeof buf, kCFStringEncodingUTF8)) buf[0] = 0;
    CFRelease(s);
    std::string n(buf);
    while (!n.empty() && n.back() == ' ') n.pop_back();
    return n;
}

AudioDeviceID FindOutput(const std::string& name) {
    if (name.empty()) {
        AudioDeviceID dev = kAudioObjectUnknown;
        UInt32 size = sizeof dev;
        const AudioObjectPropertyAddress a = Addr(kAudioHardwarePropertyDefaultOutputDevice);
        if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &size, &dev) != noErr) return kAudioObjectUnknown;
        return dev;
    }
    const AudioObjectPropertyAddress a = Addr(kAudioHardwarePropertyDevices);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, nullptr, &size) != noErr || size == 0) return kAudioObjectUnknown;
    std::vector<AudioDeviceID> devs(size / sizeof(AudioDeviceID));
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &size, devs.data()) != noErr) return kAudioObjectUnknown;
    devs.resize(size / sizeof(AudioDeviceID));
    for (AudioDeviceID d : devs)
        if (HasOutputChannels(d) && OutputName(d) == name) return d;
    return kAudioObjectUnknown;
}
} // namespace

struct NativeOutput::Impl {
    AudioComponentInstance unit = nullptr;
    AudioDeviceID device = kAudioObjectUnknown;
    Callback cb = nullptr;
    void* user = nullptr;
    int rate = 0, frames = 0;
    bool started = false;
    bool systemOutput = false;              // opened on "" (the system output): its changes are listened to
    std::atomic<bool> systemChanged{false};

    // CoreAudio's real-time thread: the same callback SDL called, in pieces the engine's buffers hold.
    static OSStatus Render(void* ref, AudioUnitRenderActionFlags*, const AudioTimeStamp*, UInt32, UInt32 nFrames, AudioBufferList* io) {
        Impl* self = static_cast<Impl*>(ref);
        if (!io || io->mNumberBuffers < 1 || !io->mBuffers[0].mData) return noErr;
        uint8_t* out = static_cast<uint8_t*>(io->mBuffers[0].mData);
        const UInt32 bytesPerFrame = sizeof(float) * 2;
        UInt32 left = std::min<UInt32>(nFrames, io->mBuffers[0].mDataByteSize / bytesPerFrame);
        while (left > 0) {
            const UInt32 n = std::min(left, kMaxPiece);
            self->cb(self->user, out, static_cast<int>(n * bytesPerFrame));
            out += n * bytesPerFrame;
            left -= n;
        }
        return noErr;
    }
    // Some CoreAudio thread: the system output changed.
    static OSStatus OnDefaultChanged(AudioObjectID, UInt32, const AudioObjectPropertyAddress*, void* ref) {
        static_cast<Impl*>(ref)->systemChanged.store(true, std::memory_order_relaxed);
        return noErr;
    }
};

NativeOutput::NativeOutput() : impl_(new Impl) {}
NativeOutput::~NativeOutput() { Close(); }

bool NativeOutput::Open(const std::string& name, int rate, int frames, Callback cb, void* userdata) {
    Close();
    Impl& m = *impl_;
    if (!cb) return false;
    const AudioDeviceID dev = FindOutput(name);
    if (dev == kAudioObjectUnknown || !HasOutputChannels(dev)) return false;

    AudioComponentDescription desc{};
    desc.componentType = kAudioUnitType_Output;
    desc.componentSubType = kAudioUnitSubType_HALOutput;
    desc.componentManufacturer = kAudioUnitManufacturer_Apple;
    AudioComponent comp = AudioComponentFindNext(nullptr, &desc);
    if (!comp || AudioComponentInstanceNew(comp, &m.unit) != noErr || !m.unit) { m.unit = nullptr; return false; }
    auto fail = [&]() { AudioComponentInstanceDispose(m.unit); m.unit = nullptr; return false; };

    AudioDeviceID d = dev;
    if (AudioUnitSetProperty(m.unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &d, sizeof d) != noErr) return fail();

    // the rate: the device's own unless one is asked for (the unit converts between the two)
    Float64 devRate = 0.0;
    UInt32 size = sizeof devRate;
    const AudioObjectPropertyAddress ra = Addr(kAudioDevicePropertyNominalSampleRate);
    if (AudioObjectGetPropertyData(dev, &ra, 0, nullptr, &size, &devRate) != noErr) devRate = 0.0;
    const int useRate = rate > 0 ? rate : static_cast<int>(devRate + 0.5);
    if (useRate < 8000 || useRate > 192000) return fail();

    // the device's buffer (CoreAudio keeps it per program, within the range the device allows)
    UInt32 want = static_cast<UInt32>(std::max(16, frames));
    AudioValueRange range{};
    size = sizeof range;
    const AudioObjectPropertyAddress rga = Addr(kAudioDevicePropertyBufferFrameSizeRange);
    if (AudioObjectGetPropertyData(dev, &rga, 0, nullptr, &size, &range) == noErr && range.mMaximum >= range.mMinimum)
        want = static_cast<UInt32>(std::clamp<Float64>(want, range.mMinimum, range.mMaximum));
    const AudioObjectPropertyAddress fa = Addr(kAudioDevicePropertyBufferFrameSize);
    (void)AudioObjectSetPropertyData(dev, &fa, 0, nullptr, sizeof want, &want);   // refused: the device keeps its own size
    UInt32 got = 0;
    size = sizeof got;
    if (AudioObjectGetPropertyData(dev, &fa, 0, nullptr, &size, &got) != noErr || got == 0) got = want;

    AudioStreamBasicDescription fmt{};   // what the engine writes: interleaved float stereo
    fmt.mSampleRate = useRate;
    fmt.mFormatID = kAudioFormatLinearPCM;
    fmt.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    fmt.mBytesPerPacket = sizeof(float) * 2;
    fmt.mFramesPerPacket = 1;
    fmt.mBytesPerFrame = sizeof(float) * 2;
    fmt.mChannelsPerFrame = 2;
    fmt.mBitsPerChannel = 32;
    if (AudioUnitSetProperty(m.unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &fmt, sizeof fmt) != noErr) return fail();
    UInt32 maxSlice = kMaxPiece;
    (void)AudioUnitSetProperty(m.unit, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &maxSlice, sizeof maxSlice);

    m.cb = cb; m.user = userdata;
    AURenderCallbackStruct rcb{};
    rcb.inputProc = &Impl::Render;
    rcb.inputProcRefCon = &m;
    if (AudioUnitSetProperty(m.unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &rcb, sizeof rcb) != noErr) return fail();
    if (AudioUnitInitialize(m.unit) != noErr) return fail();

    m.device = dev;
    m.rate = useRate;
    m.frames = static_cast<int>(got);
    m.started = false;
    m.systemChanged.store(false, std::memory_order_relaxed);
    m.systemOutput = name.empty();
    if (m.systemOutput) {
        const AudioObjectPropertyAddress da = Addr(kAudioHardwarePropertyDefaultOutputDevice);
        if (AudioObjectAddPropertyListener(kAudioObjectSystemObject, &da, &Impl::OnDefaultChanged, &m) != noErr) m.systemOutput = false;
    }
    return true;
}

void NativeOutput::Close() {
    Impl& m = *impl_;
    if (m.systemOutput) {
        const AudioObjectPropertyAddress da = Addr(kAudioHardwarePropertyDefaultOutputDevice);
        AudioObjectRemovePropertyListener(kAudioObjectSystemObject, &da, &Impl::OnDefaultChanged, &m);
        m.systemOutput = false;
    }
    if (m.unit) {
        AudioOutputUnitStop(m.unit);   // returns once the render callback is no longer running
        AudioUnitUninitialize(m.unit);
        AudioComponentInstanceDispose(m.unit);
        m.unit = nullptr;
    }
    m.device = kAudioObjectUnknown;
    m.started = false;
    m.rate = 0; m.frames = 0;
}

bool NativeOutput::Start() {
    Impl& m = *impl_;
    if (!m.unit) return false;
    m.started = AudioOutputUnitStart(m.unit) == noErr;
    return m.started;
}

bool NativeOutput::IsOpen() const { return impl_->unit != nullptr; }

bool NativeOutput::Running() const {
    const Impl& m = *impl_;
    if (!m.unit || !m.started) return false;
    UInt32 running = 0, size = sizeof running;
    if (AudioUnitGetProperty(m.unit, kAudioOutputUnitProperty_IsRunning, kAudioUnitScope_Global, 0, &running, &size) != noErr) return true;
    return running != 0;
}

int NativeOutput::Rate() const { return impl_->rate; }
int NativeOutput::Frames() const { return impl_->frames; }
bool NativeOutput::TakeSystemOutputChanged() { return impl_->systemChanged.exchange(false, std::memory_order_relaxed); }

} // namespace t8::audioout

#else   // not a Mac: no native output, main.cpp uses SDL

namespace t8::audioout {
struct NativeOutput::Impl {};
NativeOutput::NativeOutput() : impl_(new Impl) {}
NativeOutput::~NativeOutput() = default;
bool NativeOutput::Open(const std::string&, int, int, Callback, void*) { return false; }
void NativeOutput::Close() {}
bool NativeOutput::Start() { return false; }
bool NativeOutput::IsOpen() const { return false; }
bool NativeOutput::Running() const { return false; }
int NativeOutput::Rate() const { return 0; }
int NativeOutput::Frames() const { return 0; }
bool NativeOutput::TakeSystemOutputChanged() { return false; }
} // namespace t8::audioout

#endif
