// Sound output straight to an ALSA sound card on Linux (the Raspberry Pi: DAC Pro HAT, a class-compliant USB box), see AudioOut.h.
//
// Why not SDL: SDL on Linux usually plays through PulseAudio / PipeWire, which keep their own buffers on top of the card's. Here
// the card is opened directly ("plughw": ALSA converts our float stereo to the card's own sample format, nothing else), with a
// buffer of three periods of `frames`, and a thread of our own feeds it. "" (the system output) opens ALSA's "default" device,
// which on a Raspberry Pi OS desktop goes through PipeWire; a card PipeWire holds open cannot be opened directly, and main.cpp
// then falls back to the system output.
//
// Threads: Open / Close / Start / Running / ListOutputs on the screen thread. The callback runs on the output thread made by
// Start (real-time priority SCHED_FIFO when the user may have it, see tools/pi/ and docs/PI_SETUP.md; otherwise a normal thread).
// Close stops and joins the thread before the card is closed, so no callback runs after it returns. The output thread never
// writes to stderr (its lock could hold it up): underruns, the priority it got and a fatal error are logged by Close.
#include "platform/AudioOut.h"

#include <alsa/asoundlib.h>
#include <pthread.h>
#include <sched.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

namespace t8::audioout {

namespace {
// The engine's buffers are sized for 4096 frames (AudioEngine::Init): a bigger period is rendered in pieces.
constexpr int kMaxPiece = 4096;
constexpr int kPeriods = 3;          // the card's buffer: three periods (two would underrun at 128 frames on a busy Pi)
constexpr int kDefaultRate = 48000;  // "the device's own rate": the DAC Pro and USB boxes all run 48 kHz natively

struct CardOutput {
    std::string name;     // what Settings > Audio shows and saves
    std::string device;   // what snd_pcm_open takes: "plughw:CARD=<id>,DEV=<n>"
};

// Every playback device of every sound card. A card with one playback device is named after the card ("AudioBox USB 96"); a
// card with several gets the device's own name too ("vc4-hdmi-0" has one, a multi-output box may have more).
std::vector<CardOutput> ListCards() {
    std::vector<CardOutput> out;
    int card = -1;
    while (snd_card_next(&card) == 0 && card >= 0) {
        char hw[32];
        std::snprintf(hw, sizeof hw, "hw:%d", card);
        snd_ctl_t* ctl = nullptr;
        if (snd_ctl_open(&ctl, hw, 0) < 0) continue;
        snd_ctl_card_info_t* info = nullptr;
        snd_ctl_card_info_alloca(&info);
        if (snd_ctl_card_info(ctl, info) < 0) { snd_ctl_close(ctl); continue; }
        const std::string cardName = snd_ctl_card_info_get_name(info);
        const std::string cardId = snd_ctl_card_info_get_id(info);
        std::vector<std::pair<int, std::string>> devs;
        int dev = -1;
        while (snd_ctl_pcm_next_device(ctl, &dev) == 0 && dev >= 0) {
            snd_pcm_info_t* pi = nullptr;
            snd_pcm_info_alloca(&pi);
            snd_pcm_info_set_device(pi, static_cast<unsigned>(dev));
            snd_pcm_info_set_subdevice(pi, 0);
            snd_pcm_info_set_stream(pi, SND_PCM_STREAM_PLAYBACK);
            if (snd_ctl_pcm_info(ctl, pi) < 0) continue;   // a capture-only device
            devs.emplace_back(dev, snd_pcm_info_get_name(pi));
        }
        snd_ctl_close(ctl);
        for (const auto& [d, pcmName] : devs) {
            CardOutput c;
            c.name = devs.size() == 1 ? cardName : cardName + ": " + pcmName;
            c.device = "plughw:CARD=" + cardId + ",DEV=" + std::to_string(d);
            out.push_back(c);
        }
    }
    // two identical boxes: the second one gets " 2" (and so on), so each name opens one card
    std::vector<std::string> base;
    for (const CardOutput& c : out) base.push_back(c.name);
    for (size_t i = 0; i < out.size(); ++i) {
        const int same = static_cast<int>(std::count(base.begin(), base.begin() + static_cast<long>(i), base[i]));
        if (same > 0) out[i].name += " " + std::to_string(same + 1);
    }
    return out;
}

bool SetHw(snd_pcm_t* pcm, int rate, int frames, unsigned& gotRate, snd_pcm_uframes_t& gotPeriod, snd_pcm_uframes_t& gotBuffer) {
    snd_pcm_hw_params_t* hw = nullptr;
    snd_pcm_hw_params_alloca(&hw);
    if (snd_pcm_hw_params_any(pcm, hw) < 0) return false;
    if (snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED) < 0) return false;
    if (snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_FLOAT_LE) < 0) return false;   // plughw converts to the card's format
    if (snd_pcm_hw_params_set_channels(pcm, hw, 2) < 0) return false;
    // rate 0 = the card's own: no resampling, the nearest rate the card has to 48 kHz (the engine follows it, like on the Mac)
    if (rate <= 0) (void)snd_pcm_hw_params_set_rate_resample(pcm, hw, 0);
    unsigned r = static_cast<unsigned>(rate > 0 ? rate : kDefaultRate);
    if (snd_pcm_hw_params_set_rate_near(pcm, hw, &r, nullptr) < 0) return false;
    snd_pcm_uframes_t period = static_cast<snd_pcm_uframes_t>(std::max(16, frames));
    if (snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, nullptr) < 0) return false;
    snd_pcm_uframes_t buffer = period * kPeriods;
    if (snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &buffer) < 0) return false;
    if (snd_pcm_hw_params(pcm, hw) < 0) return false;
    if (snd_pcm_hw_params_get_rate(hw, &r, nullptr) < 0) return false;
    if (snd_pcm_hw_params_get_period_size(hw, &period, nullptr) < 0) return false;
    if (snd_pcm_hw_params_get_buffer_size(hw, &buffer) < 0) return false;
    gotRate = r; gotPeriod = period; gotBuffer = buffer;
    return true;
}

bool SetSw(snd_pcm_t* pcm, snd_pcm_uframes_t period) {
    snd_pcm_sw_params_t* sw = nullptr;
    snd_pcm_sw_params_alloca(&sw);
    if (snd_pcm_sw_params_current(pcm, sw) < 0) return false;
    if (snd_pcm_sw_params_set_avail_min(pcm, sw, period) < 0) return false;
    if (snd_pcm_sw_params_set_start_threshold(pcm, sw, period) < 0) return false;   // plays as soon as the first period is in
    return snd_pcm_sw_params(pcm, sw) >= 0;
}
} // namespace

struct NativeOutput::Impl {
    snd_pcm_t* pcm = nullptr;
    Callback cb = nullptr;
    void* user = nullptr;
    int rate = 0, frames = 0;
    std::thread thread;
    std::atomic<bool> stop{false};
    std::atomic<bool> dead{false};      // the card went away or failed: Running() is false, main.cpp's watchdog reopens
    std::atomic<bool> realtime{false};  // the thread got SCHED_FIFO
    std::atomic<int> underruns{0};
    std::atomic<int> lastError{0};      // the error that ended the thread (0 = none)
    std::vector<float> buf;             // one period, made in Open (the output thread never allocates)

    // The output thread: render one period, write it, repeat. An underrun (the engine was late) is recovered and counted out
    // loud once in a while; a card that was unplugged ends the thread.
    void Run() {
        sched_param sp{};
        sp.sched_priority = 70;   // above ordinary threads and the kernel's threaded interrupts (50); JACK's default is about the same
        realtime.store(pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) == 0, std::memory_order_relaxed);
        const int period = frames;
        const int bytesPerFrame = static_cast<int>(sizeof(float) * 2);
        while (!stop.load(std::memory_order_relaxed)) {
            uint8_t* out = reinterpret_cast<uint8_t*>(buf.data());
            for (int left = period; left > 0;) {
                const int n = std::min(left, kMaxPiece);
                cb(user, out, n * bytesPerFrame);
                out += n * bytesPerFrame;
                left -= n;
            }
            const float* p = buf.data();
            snd_pcm_sframes_t left = period;
            while (left > 0 && !stop.load(std::memory_order_relaxed)) {
                const int w = snd_pcm_wait(pcm, 500);   // ms; lets Close stop the thread even if the card stalls
                if (w == 0) continue;
                snd_pcm_sframes_t got = w < 0 ? w : snd_pcm_writei(pcm, p, static_cast<snd_pcm_uframes_t>(left));
                if (got == -EAGAIN) continue;
                if (got < 0) {
                    if (got == -EPIPE || got == -ESTRPIPE || got == -EINTR) {
                        underruns.fetch_add(1, std::memory_order_relaxed);   // written to the log by Close (no stderr lock here)
                        if (snd_pcm_recover(pcm, static_cast<int>(got), 1) >= 0) continue;
                    }
                    lastError.store(static_cast<int>(got), std::memory_order_relaxed);   // logged by Close
                    dead.store(true, std::memory_order_relaxed);
                    return;
                }
                p += got * 2;
                left -= got;
            }
        }
    }
};

NativeOutput::NativeOutput() : impl_(new Impl) {}
NativeOutput::~NativeOutput() { Close(); }

std::vector<std::string> NativeOutput::ListOutputs() {
    std::vector<std::string> names;
    for (const CardOutput& c : ListCards()) names.push_back(c.name);
    return names;
}

bool NativeOutput::Open(const std::string& name, int rate, int frames, Callback cb, void* userdata) {
    Close();
    Impl& m = *impl_;
    if (!cb) return false;
    std::string device = "default";
    if (!name.empty()) {
        device.clear();
        for (const CardOutput& c : ListCards()) if (c.name == name) device = c.device;
        if (device.empty()) return false;   // not plugged in: main.cpp falls back to the system output
    }
    snd_pcm_t* pcm = nullptr;
    // non-blocking open: a card that another program holds fails at once instead of hanging the screen
    if (const int err = snd_pcm_open(&pcm, device.c_str(), SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK); err < 0) {
        std::fprintf(stderr, "Audio: cannot open \"%s\" (%s): %s\n", name.empty() ? "system output" : name.c_str(), device.c_str(), snd_strerror(err));
        return false;
    }
    (void)snd_pcm_nonblock(pcm, 0);   // the output thread waits in snd_pcm_wait, then writes
    unsigned gotRate = 0;
    snd_pcm_uframes_t period = 0, buffer = 0;
    if (!SetHw(pcm, rate, frames, gotRate, period, buffer) || !SetSw(pcm, period) || gotRate < 8000 || gotRate > 192000 || period == 0) {
        std::fprintf(stderr, "Audio: \"%s\" refused float stereo at %d Hz / %d frames\n", device.c_str(), rate > 0 ? rate : kDefaultRate, frames);
        snd_pcm_close(pcm);
        return false;
    }
    if (snd_pcm_prepare(pcm) < 0) { snd_pcm_close(pcm); return false; }
    m.pcm = pcm;
    m.cb = cb; m.user = userdata;
    m.rate = static_cast<int>(gotRate);
    m.frames = static_cast<int>(period);
    m.buf.assign(static_cast<size_t>(period) * 2, 0.0f);
    m.stop.store(false); m.dead.store(false);
    m.underruns.store(0); m.lastError.store(0); m.realtime.store(false);
    std::fprintf(stderr, "Audio: \"%s\" (%s) at %u Hz, %lu frames x %lu\n", name.empty() ? "system output" : name.c_str(), device.c_str(),
                 gotRate, static_cast<unsigned long>(period), static_cast<unsigned long>(period ? buffer / period : 0));
    return true;
}

void NativeOutput::Close() {
    Impl& m = *impl_;
    m.stop.store(true);
    if (m.thread.joinable()) {
        m.thread.join();   // no callback after this
        if (const int e = m.lastError.load(); e != 0) std::fprintf(stderr, "Audio: the card stopped (%s)\n", snd_strerror(e));
        std::fprintf(stderr, "Audio: closed after %d underruns (sound thread %s)\n", m.underruns.load(),
                     m.realtime.load() ? "real-time" : "NOT real-time: see docs/PI_SETUP.md");
    }
    if (m.pcm) {
        snd_pcm_drop(m.pcm);
        snd_pcm_close(m.pcm);
        m.pcm = nullptr;
    }
    m.rate = 0; m.frames = 0;
    m.dead.store(false);
}

bool NativeOutput::Start() {
    Impl& m = *impl_;
    if (!m.pcm || m.dead.load()) return false;
    if (m.thread.joinable()) return true;   // already running
    m.stop.store(false);
    m.thread = std::thread([&m] { m.Run(); });
    return true;
}

bool NativeOutput::IsOpen() const { return impl_->pcm != nullptr; }
bool NativeOutput::Running() const { return impl_->pcm && impl_->thread.joinable() && !impl_->dead.load(std::memory_order_relaxed); }
int NativeOutput::Rate() const { return impl_->rate; }
int NativeOutput::Frames() const { return impl_->frames; }
bool NativeOutput::TakeSystemOutputChanged() { return false; }   // ALSA has no "system output changed" notice; unplugging is caught by Running

} // namespace t8::audioout
