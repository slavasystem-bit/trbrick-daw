#pragma once
// Which MIDI input ports TR-Brick listens to (no CoreMIDI here, so the rule is tested by t8_selftest on any system).
// The Launchkey Mini MK4 shows two ports: its keys come on the "MIDI" one, its pads / knobs / buttons in DAW mode on the "DAW" one.
// The rule needs "launchkey" somewhere in the name and, for the second port, "daw" (macOS: "... DAW Out"). On Linux the ALSA
// names depend on the kernel: newer ones show the device's own "... DAW In/Out", older ones only number the ports ("... MIDI 2"),
// and a long name can be cut to "... DA". Ardour's Launchkey MK4 driver matches the same three forms (DAW | MIDI 2 | DA at the end).
#include <string>

namespace t8::midi {

enum class PortKind { None, Keys, Daw };

inline PortKind ClassifyPort(const std::string& name) {
    std::string n;
    n.reserve(name.size());
    for (char c : name) n += static_cast<char>((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
    if (n.find("launchkey") == std::string::npos) return PortKind::None;
    while (!n.empty() && n.back() == ' ') n.pop_back();
    auto endsWith = [&n](const char* tail) { const std::string t(tail); return n.size() >= t.size() && n.compare(n.size() - t.size(), t.size(), t) == 0; };
    if (n.find("daw") != std::string::npos || endsWith("midi 2") || endsWith(" da")) return PortKind::Daw;
    return PortKind::Keys;
}

} // namespace t8::midi
