// MIDI on Linux through the ALSA sequencer (the ports `aconnect -l` lists), see MidiInput.h.
//
// Why the sequencer and not raw MIDI: a raw MIDI device can be opened by one program only, and on a Raspberry Pi OS desktop
// PipeWire's MIDI bridge may already hold it. Sequencer ports can be shared.
//
// Two sequencer clients, so that no handle is used by two threads at once:
//   - the reader ("TR-Brick", port "TR-Brick In"): only the reader thread reads its events. The Launchkey's ports are
//     subscribed to its port, and so is the system's announce port (a device plugged in or out wakes Poll at once);
//   - the control client ("TR-Brick Control", port "TR-Brick Out"): only the screen thread uses it, to list ports, to make and
//     remove the subscriptions, and to send to the Launchkey's DAW port (DAW mode, pad lights, the screen's SysEx).
//     Its port is subscribed to the DAW port: a USB device's sequencer port opens its MIDI output only while someone is
//     subscribed to it, so a message sent straight to the port with no subscription is dropped without an error (the first
//     run on a Raspberry Pi: the Launchkey heard nothing, no DAW mode, no screen).
// Which port a message came from (keys or DAW) is looked up in a table of atomics the screen thread writes, so the reader never
// takes a lock. The reader stops on a byte written to a pipe it polls, and Stop joins it: no handler call after Stop returns.
#include "platform/MidiInput.h"

#include <alsa/asoundlib.h>
#include <poll.h>
#include <unistd.h>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <thread>
#include <vector>

namespace t8::midi {

namespace {
constexpr int kMaxSysex = 2048;   // the largest message sent: a screen picture, 1225 bytes

std::string PortFullName(snd_seq_client_info_t* ci, snd_seq_port_info_t* pi) {
    // the port's name usually starts with the device's name; the client name is put in front in case it does not
    return std::string(snd_seq_client_info_get_name(ci)) + " " + snd_seq_port_info_get_name(pi);
}
} // namespace

struct MidiInput::Impl {
    struct Conn { int client = -1, port = -1; PortKind kind = PortKind::None; std::string name; };
    snd_seq_t* reader = nullptr;     // reader thread only (after Start)
    snd_seq_t* control = nullptr;    // screen thread only
    int readerClient = -1, readerPort = -1;
    int controlClient = -1, outPort = -1;
    int dawClient = -1, dawPort = -1;
    bool dawLinked = false;               // TR-Brick Out is subscribed to the DAW port (see the top of the file)
    snd_midi_event_t* decoder = nullptr;   // reader thread
    snd_midi_event_t* encoder = nullptr;   // screen thread
    Handler handler = nullptr;
    void* ctx = nullptr;
    std::vector<Conn> conns;
    std::atomic<bool> setupChanged{true};
    std::atomic<uint8_t> kindOf[256 * 256];   // [client * 256 + port] = PortKind, written by the screen, read by the reader
    int wakePipe[2] = {-1, -1};
    std::thread thread;

    Impl() { for (auto& k : kindOf) k.store(0, std::memory_order_relaxed); }

    void SetKind(int client, int port, PortKind k) {
        if (client >= 0 && client < 256 && port >= 0 && port < 256) kindOf[client * 256 + port].store(static_cast<uint8_t>(k), std::memory_order_relaxed);
    }

    void Deliver(const snd_seq_event_t* ev) {
        if (ev->source.client == SND_SEQ_CLIENT_SYSTEM) {   // a client or port came or went
            switch (ev->type) {
            case SND_SEQ_EVENT_CLIENT_START: case SND_SEQ_EVENT_CLIENT_EXIT: case SND_SEQ_EVENT_CLIENT_CHANGE:
            case SND_SEQ_EVENT_PORT_START: case SND_SEQ_EVENT_PORT_EXIT: case SND_SEQ_EVENT_PORT_CHANGE:
                setupChanged.store(true); break;
            default: break;
            }
            return;
        }
        // snd_seq_addr_t holds client and port in unsigned char: always inside the table
        const PortKind kind = static_cast<PortKind>(kindOf[ev->source.client * 256 + ev->source.port].load(std::memory_order_relaxed));
        if (kind == PortKind::None || !handler) return;
        if (ev->type == SND_SEQ_EVENT_SYSEX) {   // already raw bytes (a long one can come in pieces; MidiParser reads them as a stream)
            handler(ctx, kind, static_cast<const uint8_t*>(ev->data.ext.ptr), static_cast<int>(ev->data.ext.len));
            return;
        }
        uint8_t bytes[16];
        const long n = snd_midi_event_decode(decoder, bytes, sizeof bytes, ev);
        if (n > 0) handler(ctx, kind, bytes, static_cast<int>(n));
    }

    // Subscribes TR-Brick Out to the DAW port. EBUSY = it already is. Screen thread.
    bool LinkDaw() {
        if (dawClient < 0 || outPort < 0) return false;
        const int err = snd_seq_connect_to(control, outPort, dawClient, dawPort);
        if (err < 0 && err != -EBUSY) { std::fprintf(stderr, "MIDI: cannot send to %d:%d: %s\n", dawClient, dawPort, snd_strerror(err)); return false; }
        return true;
    }
    void UnlinkDaw() {   // the port may be gone already (the system then dropped the subscription itself): errors are ignored
        if (dawLinked && dawClient >= 0 && outPort >= 0) (void)snd_seq_disconnect_to(control, outPort, dawClient, dawPort);
        dawLinked = false;
    }

    void Run() {
        const int nfd = snd_seq_poll_descriptors_count(reader, POLLIN);
        std::vector<pollfd> fds(static_cast<size_t>(nfd) + 1);
        snd_seq_poll_descriptors(reader, fds.data(), static_cast<unsigned>(nfd), POLLIN);
        fds[static_cast<size_t>(nfd)] = pollfd{wakePipe[0], POLLIN, 0};
        for (;;) {
            if (poll(fds.data(), fds.size(), -1) < 0) {
                if (errno == EINTR) continue;
                std::fprintf(stderr, "MIDI: the reader stopped (poll failed)\n");
                return;
            }
            if (fds[static_cast<size_t>(nfd)].revents & (POLLIN | POLLERR | POLLHUP | POLLNVAL)) return;   // Stop
            bool broken = false;
            for (int i = 0; i < nfd; ++i) if (fds[static_cast<size_t>(i)].revents & (POLLERR | POLLNVAL)) broken = true;
            if (broken) { std::fprintf(stderr, "MIDI: the sequencer failed, the reader stopped\n"); return; }   // no busy loop
            for (;;) {
                snd_seq_event_t* ev = nullptr;
                const int r = snd_seq_event_input(reader, &ev);
                if (r == -EAGAIN || r == -ENOENT) break;
                if (r == -ENOSPC) { std::fprintf(stderr, "MIDI: input overrun, some messages were lost\n"); continue; }
                if (r < 0) break;
                if (ev) Deliver(ev);
                if (snd_seq_event_input_pending(reader, 0) <= 0) break;
            }
        }
    }
};

MidiInput::MidiInput() : impl_(new Impl) {}
MidiInput::~MidiInput() { Stop(); }

bool MidiInput::Start(Handler handler, void* ctx) {
    Impl& m = *impl_;
    if (m.reader) return true;
    m.handler = handler; m.ctx = ctx;
    auto fail = [this](const char* why) { std::fprintf(stderr, "MIDI: %s, no MIDI devices\n", why); Stop(); return false; };
    if (snd_seq_open(&m.reader, "default", SND_SEQ_OPEN_INPUT, SND_SEQ_NONBLOCK) < 0) { m.reader = nullptr; return fail("no ALSA sequencer (snd-seq not loaded?)"); }
    if (snd_seq_open(&m.control, "default", SND_SEQ_OPEN_OUTPUT, 0) < 0) { m.control = nullptr; return fail("cannot open the ALSA sequencer"); }
    snd_seq_set_client_name(m.reader, "TR-Brick");
    snd_seq_set_client_name(m.control, "TR-Brick Control");
    m.readerClient = snd_seq_client_id(m.reader);
    m.controlClient = snd_seq_client_id(m.control);
    m.readerPort = snd_seq_create_simple_port(m.reader, "TR-Brick In", SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
                                              SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);
    if (m.readerPort < 0) return fail("cannot make an input port");
    m.outPort = snd_seq_create_simple_port(m.control, "TR-Brick Out", SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ,
                                           SND_SEQ_PORT_TYPE_MIDI_GENERIC | SND_SEQ_PORT_TYPE_APPLICATION);   // < 0: input still works
    (void)snd_seq_set_output_buffer_size(m.control, kMaxSysex * 2);
    (void)snd_seq_set_client_pool_output(m.control, kMaxSysex * 2);
    (void)snd_seq_connect_from(m.reader, m.readerPort, SND_SEQ_CLIENT_SYSTEM, SND_SEQ_PORT_SYSTEM_ANNOUNCE);   // devices that come and go
    if (snd_midi_event_new(16, &m.decoder) < 0 || snd_midi_event_new(kMaxSysex, &m.encoder) < 0) return fail("no memory for the MIDI decoder");
    snd_midi_event_no_status(m.decoder, 1);   // every message whole, with its status byte (no running status)
    if (pipe(m.wakePipe) != 0) { m.wakePipe[0] = m.wakePipe[1] = -1; return fail("no pipe"); }
    m.setupChanged.store(true);
    m.thread = std::thread([&m] { m.Run(); });
    return true;
}

void MidiInput::Stop() {
    Impl& m = *impl_;
    if (m.thread.joinable()) {
        const char b = 1;
        if (write(m.wakePipe[1], &b, 1) != 1) std::fprintf(stderr, "MIDI: cannot wake the reader\n");
        m.thread.join();   // no handler call after this
    }
    if (m.control) {
        m.UnlinkDaw();
        for (const Impl::Conn& c : m.conns) {
            snd_seq_addr_t src{static_cast<unsigned char>(c.client), static_cast<unsigned char>(c.port)};
            snd_seq_addr_t dst{static_cast<unsigned char>(m.readerClient), static_cast<unsigned char>(m.readerPort)};
            snd_seq_port_subscribe_t* sub = nullptr;
            snd_seq_port_subscribe_alloca(&sub);
            snd_seq_port_subscribe_set_sender(sub, &src);
            snd_seq_port_subscribe_set_dest(sub, &dst);
            (void)snd_seq_unsubscribe_port(m.control, sub);
        }
        snd_seq_close(m.control); m.control = nullptr;
    }
    if (m.reader) { snd_seq_close(m.reader); m.reader = nullptr; }
    if (m.decoder) { snd_midi_event_free(m.decoder); m.decoder = nullptr; }
    if (m.encoder) { snd_midi_event_free(m.encoder); m.encoder = nullptr; }
    for (int& fd : m.wakePipe) if (fd >= 0) { close(fd); fd = -1; }
    for (const Impl::Conn& c : m.conns) m.SetKind(c.client, c.port, PortKind::None);
    m.conns.clear();
    m.dawClient = m.dawPort = -1;
    m.dawLinked = false;
    m.readerClient = m.readerPort = m.controlClient = m.outPort = -1;
    connected_.clear(); hasKeys_ = hasDaw_ = hasDawOut_ = false;
}

bool MidiInput::Poll(bool force) {
    Impl& m = *impl_;
    if (!m.control || m.readerPort < 0) return false;
    if (!m.setupChanged.exchange(false) && !force) return false;
    std::vector<Impl::Conn> want;
    int dawClient = -1, dawPort = -1;
    snd_seq_client_info_t* ci = nullptr;
    snd_seq_port_info_t* pi = nullptr;
    snd_seq_client_info_alloca(&ci);
    snd_seq_port_info_alloca(&pi);
    snd_seq_client_info_set_client(ci, -1);
    while (snd_seq_query_next_client(m.control, ci) >= 0) {
        const int client = snd_seq_client_info_get_client(ci);
        if (client == SND_SEQ_CLIENT_SYSTEM || client == m.readerClient || client == m.controlClient) continue;
        snd_seq_port_info_set_client(pi, client);
        snd_seq_port_info_set_port(pi, -1);
        while (snd_seq_query_next_port(m.control, pi) >= 0) {
            const unsigned caps = snd_seq_port_info_get_capability(pi);
            if (caps & SND_SEQ_PORT_CAP_NO_EXPORT) continue;
            const std::string name = PortFullName(ci, pi);
            const PortKind kind = ClassifyPort(name);
            if (kind == PortKind::None) continue;
            const int port = snd_seq_port_info_get_port(pi);
            if ((caps & SND_SEQ_PORT_CAP_READ) && (caps & SND_SEQ_PORT_CAP_SUBS_READ)) {   // it sends to us
                Impl::Conn c; c.client = client; c.port = port; c.kind = kind; c.name = name;
                want.push_back(c);
            }
            if (kind == PortKind::Daw && dawClient < 0 && (caps & SND_SEQ_PORT_CAP_WRITE) && (caps & SND_SEQ_PORT_CAP_SUBS_WRITE)) { dawClient = client; dawPort = port; }   // we send to it
        }
    }
    auto same = [](const Impl::Conn& a, const Impl::Conn& b) { return a.client == b.client && a.port == b.port && a.kind == b.kind && a.name == b.name; };
    bool changed = false;
    for (const Impl::Conn& old : m.conns) {   // ports that went away (the system already dropped their subscription)
        bool still = false;
        for (const Impl::Conn& w : want) if (same(w, old)) still = true;
        if (!still) { m.SetKind(old.client, old.port, PortKind::None); changed = true; std::fprintf(stderr, "MIDI: closed \"%s\"\n", old.name.c_str()); }
    }
    std::vector<Impl::Conn> now;
    for (const Impl::Conn& w : want) {        // ports that came (or are still there)
        bool had = false;
        for (const Impl::Conn& old : m.conns) if (same(w, old)) had = true;
        if (!had) {
            snd_seq_addr_t src{static_cast<unsigned char>(w.client), static_cast<unsigned char>(w.port)};
            snd_seq_addr_t dst{static_cast<unsigned char>(m.readerClient), static_cast<unsigned char>(m.readerPort)};
            snd_seq_port_subscribe_t* sub = nullptr;
            snd_seq_port_subscribe_alloca(&sub);
            snd_seq_port_subscribe_set_sender(sub, &src);
            snd_seq_port_subscribe_set_dest(sub, &dst);
            m.SetKind(w.client, w.port, w.kind);   // before the first message can arrive
            const int err = snd_seq_subscribe_port(m.control, sub);
            if (err < 0 && err != -EBUSY) {        // EBUSY: already subscribed (e.g. after a missed notice)
                m.SetKind(w.client, w.port, PortKind::None);
                std::fprintf(stderr, "MIDI: cannot listen to \"%s\": %s\n", w.name.c_str(), snd_strerror(err));
                continue;
            }
            changed = true;
            std::fprintf(stderr, "MIDI: listening to \"%s\" (%s)\n", w.name.c_str(), w.kind == PortKind::Daw ? "DAW port" : "keys");
        }
        now.push_back(w);
    }
    m.conns = now;
    if (dawClient != m.dawClient || dawPort != m.dawPort) {
        m.UnlinkDaw();
        m.dawClient = dawClient; m.dawPort = dawPort; changed = true;
        m.dawLinked = m.LinkDaw();
        if (m.dawLinked) std::fprintf(stderr, "MIDI: sending to %d:%d\n", dawClient, dawPort);
    } else if (m.dawClient >= 0 && !m.dawLinked) {   // it failed before: try again (every 2 s at most)
        m.dawLinked = m.LinkDaw();
        if (m.dawLinked) { changed = true; std::fprintf(stderr, "MIDI: sending to %d:%d\n", m.dawClient, m.dawPort); }
    }
    hasDawOut_ = m.dawLinked;
    if (!changed) return false;
    hasKeys_ = hasDaw_ = false;
    connected_.clear();
    for (const Impl::Conn& c : m.conns) {
        if (c.kind == PortKind::Keys) hasKeys_ = true;
        if (c.kind == PortKind::Daw) hasDaw_ = true;
        if (connected_.empty()) connected_ = c.name;
    }
    return true;
}

bool MidiInput::SendDaw(const uint8_t* bytes, int len) {
    Impl& m = *impl_;
    if (!m.control || m.outPort < 0 || !m.dawLinked || !bytes || len <= 0 || len > 1280) return false;   // the largest: a screen picture, 1225 bytes
    snd_midi_event_reset_encode(m.encoder);
    bool sent = false;
    for (long at = 0; at < len;) {
        snd_seq_event_t ev;
        snd_seq_ev_clear(&ev);
        const long used = snd_midi_event_encode(m.encoder, bytes + at, len - at, &ev);
        if (used <= 0) return false;
        at += used;
        if (ev.type == SND_SEQ_EVENT_NONE) continue;   // a message not finished yet (the rest is further on)
        snd_seq_ev_set_source(&ev, static_cast<unsigned char>(m.outPort));
        snd_seq_ev_set_dest(&ev, static_cast<unsigned char>(m.dawClient), static_cast<unsigned char>(m.dawPort));
        snd_seq_ev_set_direct(&ev);
        if (snd_seq_event_output_direct(m.control, &ev) < 0) return false;
        sent = true;
    }
    return sent;
}

} // namespace t8::midi
