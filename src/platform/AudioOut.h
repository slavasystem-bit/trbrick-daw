#pragma once
// Sound output straight to the Mac's audio system (CoreAudio's HAL output unit), without SDL's audio queue.
//
// Why: SDL2 on the Mac plays through an AudioQueue and keeps at least 15 ms of buffers queued, doubled (at 128 frames that is
// 12 buffers, ~35 ms). Everything the engine renders, a MIDI key included, was heard that much later. The HAL output unit asks
// for each buffer just before the device plays it, so a key is heard about one buffer (~3-6 ms) plus the device's own latency
// after it is pressed.
//
// The callback has SDL's shape (userdata, interleaved float stereo bytes, length), so main.cpp hands it the same AudioCallback.
// It runs on CoreAudio's real-time thread. Elsewhere (Linux builds of the tests and CI) Open always fails and main.cpp uses SDL.
//
// Threads: Open / Close / Start / Running / TakeSystemOutputChanged are called from the screen thread.
#include <cstdint>
#include <memory>
#include <string>

namespace t8::audioout {

using Callback = void (*)(void* userdata, uint8_t* stream, int len);

class NativeOutput {
public:
    NativeOutput();
    ~NativeOutput();
    NativeOutput(const NativeOutput&) = delete;
    NativeOutput& operator=(const NativeOutput&) = delete;

    // Opens the output called `name` (as SDL lists it; "" = the system output) at `rate` Hz (0 = the device's own rate; another
    // rate is converted by the unit) with about `frames` frames per callback. Stays stopped until Start. False = not opened
    // (not a Mac, no such device, CoreAudio refused): nothing is left open.
    bool Open(const std::string& name, int rate, int frames, Callback cb, void* userdata);
    void Close();                 // no callback runs after this returns
    bool Start();
    bool IsOpen() const;
    bool Running() const;         // started and not stopped by the system
    int Rate() const;             // the rate the callback is rendered at
    int Frames() const;           // the device's buffer size actually set
    // True once after the system output changed (AirPods, headphones...) while it was the one opened: the screen reopens it.
    bool TakeSystemOutputChanged();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace t8::audioout
