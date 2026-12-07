// MIDI input, see MidiInput.h. CoreMIDI on the Mac, an empty shell elsewhere.
#include "platform/MidiInput.h"
#include <cstdio>
#include <vector>

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <CoreMIDI/CoreMIDI.h>
#include <atomic>

// MIDIInputPortCreate / MIDIPacketList are marked deprecated since macOS 11 in favour of the MIDI 2.0 event lists, but they
// keep working on every macOS and are far simpler for plain MIDI 1.0 devices.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

namespace t8::midi {

namespace {
std::string EndpointName(MIDIEndpointRef ep) {
    CFStringRef s = nullptr;
    if (MIDIObjectGetStringProperty(ep, kMIDIPropertyDisplayName, &s) != noErr || !s) {
        if (MIDIObjectGetStringProperty(ep, kMIDIPropertyName, &s) != noErr || !s) return std::string();
    }
    char buf[256] = {0};
    if (!CFStringGetCString(s, buf, sizeof buf, kCFStringEncodingUTF8)) buf[0] = 0;
    CFRelease(s);
    return std::string(buf);
}
} // namespace

struct MidiInput::Impl {
    struct Conn { MIDIUniqueID id = 0; MIDIEndpointRef ep = 0; PortKind kind = PortKind::None; std::string name; };
    MIDIClientRef client = 0;
    MIDIPortRef port = 0;
    MIDIPortRef outPort = 0;
    MIDIEndpointRef dawOut = 0;      // the Launchkey's DAW destination (0 = none)
    MIDIUniqueID dawOutId = 0;
    Handler handler = nullptr;
    void* ctx = nullptr;
    std::vector<Conn> conns;
    std::atomic<bool> setupChanged{true};

    // CoreMIDI's thread. srcRefCon carries the port kind given to MIDIPortConnectSource.
    static void Read(const MIDIPacketList* list, void* readRefCon, void* srcRefCon) {
        Impl* self = static_cast<Impl*>(readRefCon);
        if (!self || !self->handler || !list) return;
        const PortKind kind = static_cast<PortKind>(reinterpret_cast<intptr_t>(srcRefCon));
        const MIDIPacket* p = &list->packet[0];
        for (UInt32 i = 0; i < list->numPackets; ++i) {
            self->handler(self->ctx, kind, p->data, static_cast<int>(p->length));
            p = MIDIPacketNext(p);
        }
    }
    // Delivered on the run loop of the thread that made the client (the screen's; SDL runs it while it reads events).
    static void Notify(const MIDINotification* n, void* refCon) {
        Impl* self = static_cast<Impl*>(refCon);
        if (self && n && n->messageID == kMIDIMsgSetupChanged) self->setupChanged.store(true);
    }
};

MidiInput::MidiInput() : impl_(new Impl) {}
MidiInput::~MidiInput() { Stop(); }

bool MidiInput::Start(Handler handler, void* ctx) {
    if (impl_->client) return true;
    impl_->handler = handler;
    impl_->ctx = ctx;
    if (MIDIClientCreate(CFSTR("TR-Brick"), &Impl::Notify, impl_.get(), &impl_->client) != noErr) { impl_->client = 0; return false; }
    if (MIDIInputPortCreate(impl_->client, CFSTR("TR-Brick In"), &Impl::Read, impl_.get(), &impl_->port) != noErr) {
        MIDIClientDispose(impl_->client); impl_->client = 0; impl_->port = 0;
        return false;
    }
    if (MIDIOutputPortCreate(impl_->client, CFSTR("TR-Brick Out"), &impl_->outPort) != noErr) impl_->outPort = 0;   // input still works
    impl_->setupChanged.store(true);
    return true;
}

void MidiInput::Stop() {
    if (!impl_ || !impl_->client) return;
    if (impl_->port) MIDIPortDispose(impl_->port);   // no Read call after this returns
    if (impl_->outPort) MIDIPortDispose(impl_->outPort);
    MIDIClientDispose(impl_->client);
    impl_->port = 0; impl_->outPort = 0; impl_->client = 0;
    impl_->dawOut = 0; impl_->dawOutId = 0;
    impl_->conns.clear();
    connected_.clear(); hasKeys_ = hasDaw_ = hasDawOut_ = false;
}

bool MidiInput::Poll(bool force) {
    if (!impl_->client || !impl_->port) return false;
    if (!impl_->setupChanged.exchange(false) && !force) return false;
    std::vector<Impl::Conn> want;
    const ItemCount n = MIDIGetNumberOfSources();
    for (ItemCount i = 0; i < n; ++i) {
        MIDIEndpointRef ep = MIDIGetSource(i);
        if (!ep) continue;
        SInt32 offline = 0;
        if (MIDIObjectGetIntegerProperty(ep, kMIDIPropertyOffline, &offline) == noErr && offline) continue;
        Impl::Conn c;
        c.ep = ep;
        c.name = EndpointName(ep);
        c.kind = ClassifyPort(c.name);
        if (c.kind == PortKind::None) continue;
        if (MIDIObjectGetIntegerProperty(ep, kMIDIPropertyUniqueID, &c.id) != noErr) continue;
        want.push_back(c);
    }
    bool changed = false;
    for (const Impl::Conn& old : impl_->conns) {   // ports that went away
        bool still = false;
        for (const Impl::Conn& w : want) if (w.id == old.id && w.ep == old.ep && w.kind == old.kind) still = true;
        if (!still) { MIDIPortDisconnectSource(impl_->port, old.ep); changed = true; std::fprintf(stderr, "MIDI: closed \"%s\"\n", old.name.c_str()); }
    }
    std::vector<Impl::Conn> now;
    for (const Impl::Conn& w : want) {             // ports that came (or are still there)
        bool had = false;
        for (const Impl::Conn& old : impl_->conns) if (w.id == old.id && w.ep == old.ep && w.kind == old.kind) had = true;
        if (!had) {
            if (MIDIPortConnectSource(impl_->port, w.ep, reinterpret_cast<void*>(static_cast<intptr_t>(w.kind))) != noErr) continue;
            changed = true;
            std::fprintf(stderr, "MIDI: listening to \"%s\" (%s)\n", w.name.c_str(), w.kind == PortKind::Daw ? "DAW port" : "keys");
        }
        now.push_back(w);
    }
    impl_->conns = now;
    {   // the DAW destination (for DAW mode, pad lights, the screen)
        MIDIEndpointRef found = 0; MIDIUniqueID foundId = 0;
        const ItemCount nd = MIDIGetNumberOfDestinations();
        for (ItemCount i = 0; i < nd && !found; ++i) {
            MIDIEndpointRef ep = MIDIGetDestination(i);
            if (!ep) continue;
            SInt32 offline = 0;
            if (MIDIObjectGetIntegerProperty(ep, kMIDIPropertyOffline, &offline) == noErr && offline) continue;
            if (ClassifyPort(EndpointName(ep)) != PortKind::Daw) continue;
            MIDIUniqueID id = 0;
            if (MIDIObjectGetIntegerProperty(ep, kMIDIPropertyUniqueID, &id) != noErr) continue;
            found = ep; foundId = id;
        }
        if (found != impl_->dawOut || foundId != impl_->dawOutId) {
            impl_->dawOut = found; impl_->dawOutId = foundId; changed = true;
            if (found) std::fprintf(stderr, "MIDI: sending to \"%s\"\n", EndpointName(found).c_str());
        }
        hasDawOut_ = impl_->dawOut != 0 && impl_->outPort != 0;
    }
    if (!changed) return false;
    hasKeys_ = hasDaw_ = false;
    connected_.clear();
    for (const Impl::Conn& c : impl_->conns) {
        if (c.kind == PortKind::Keys) hasKeys_ = true;
        if (c.kind == PortKind::Daw) hasDaw_ = true;
        if (connected_.empty()) connected_ = c.name;
    }
    return true;
}

bool MidiInput::SendDaw(const uint8_t* bytes, int len) {
    if (!impl_->outPort || !impl_->dawOut || !bytes || len <= 0 || len > 1280) return false;   // the largest: a screen picture, 1225 bytes
    alignas(4) Byte buf[1400];   // a MIDIPacketList (UInt32 fields)
    MIDIPacketList* list = reinterpret_cast<MIDIPacketList*>(buf);
    MIDIPacket* pkt = MIDIPacketListInit(list);
    pkt = MIDIPacketListAdd(list, sizeof buf, pkt, 0, static_cast<ByteCount>(len), bytes);
    if (!pkt) return false;
    return MIDISend(impl_->outPort, impl_->dawOut, list) == noErr;
}

} // namespace t8::midi

#pragma clang diagnostic pop

#else   // not a Mac: no MIDI system, nothing is ever connected

namespace t8::midi {
struct MidiInput::Impl {};
MidiInput::MidiInput() : impl_(new Impl) {}
MidiInput::~MidiInput() { Stop(); }
bool MidiInput::Start(Handler, void*) { return false; }
void MidiInput::Stop() {}
bool MidiInput::Poll(bool) { return false; }
bool MidiInput::SendDaw(const uint8_t*, int) { return false; }
} // namespace t8::midi

#endif
