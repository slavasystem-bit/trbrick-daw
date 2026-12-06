#pragma once
// Which MIDI input ports TR-Brick listens to (no CoreMIDI here, so the rule is tested by t8_selftest on any system).
// The Launchkey Mini MK4 shows two ports: its keys come on the "MIDI" one, its pads / knobs / buttons in DAW mode on the "DAW" one.
// Port names as macOS shows them are not checked against a real device yet; the rule only needs "launchkey" and, for the
// second port, "daw" somewhere in the name (Ardour's driver matches the same words).
#include <string>

namespace t8::midi {

enum class PortKind { None, Keys, Daw };

inline PortKind ClassifyPort(const std::string& name) {
    std::string n;
    n.reserve(name.size());
    for (char c : name) n += static_cast<char>((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
    if (n.find("launchkey") == std::string::npos) return PortKind::None;
    return n.find("daw") != std::string::npos ? PortKind::Daw : PortKind::Keys;
}

} // namespace t8::midi
