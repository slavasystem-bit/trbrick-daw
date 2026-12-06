#pragma once
// MIDI input from the Mac's MIDI system (CoreMIDI). Elsewhere (the Linux builds of the tests and CI) it is an empty shell that
// finds no device, so the program builds and runs the same without MIDI.
//
// Threads: Start / Stop / Poll are called from the screen thread. The handler is called on CoreMIDI's own thread with the raw
// bytes of each packet and must not touch the screen's state. CoreMIDI never calls it again once Stop has returned.
#include "platform/MidiPorts.h"
#include <cstdint>
#include <memory>
#include <string>

namespace t8::midi {

using Handler = void (*)(void* ctx, PortKind kind, const uint8_t* bytes, int len);

class MidiInput {
public:
    MidiInput();
    ~MidiInput();
    MidiInput(const MidiInput&) = delete;
    MidiInput& operator=(const MidiInput&) = delete;

    bool Start(Handler handler, void* ctx);   // false: no MIDI system (not a Mac) or CoreMIDI refused
    void Stop();
    // Looks for ports that came or went: at once when macOS said the MIDI setup changed, else only when `force` (the screen
    // forces it about every 2 s, in case a notice was missed). Returns true when the connected ports changed; ConnectedName() is
    // then the first port now connected ("" = none).
    bool Poll(bool force);
    const std::string& ConnectedName() const { return connected_; }
    bool HasKeys() const { return hasKeys_; }
    bool HasDaw() const { return hasDaw_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::string connected_;
    bool hasKeys_ = false, hasDaw_ = false;
};

} // namespace t8::midi
