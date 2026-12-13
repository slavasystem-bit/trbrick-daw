// No MIDI system on this system (see MidiInput.h): nothing is ever connected.
#include "platform/MidiInput.h"

namespace t8::midi {
struct MidiInput::Impl {};
MidiInput::MidiInput() : impl_(new Impl) {}
MidiInput::~MidiInput() { Stop(); }
bool MidiInput::Start(Handler, void*) { return false; }
void MidiInput::Stop() {}
bool MidiInput::Poll(bool) { return false; }
bool MidiInput::SendDaw(const uint8_t*, int) { return false; }
} // namespace t8::midi
