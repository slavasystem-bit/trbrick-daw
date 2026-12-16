#pragma once
// The on-screen keyboard of a touch screen (Raspberry Pi OS: squeekboard). TR-Brick runs as an X11 window there, so the
// keyboard does not come up by itself when a text field is touched: it is asked for over D-Bus (sm.puri.OSK0) while a
// field is being typed in, and put away after. Elsewhere (macOS, no squeekboard) this does nothing.
#include <cstdlib>

namespace t8::platform {

inline void ShowScreenKeyboard(bool show) {
#if defined(__linux__)
    // in the background (&): the program never waits for it; no squeekboard = a silent no-op
    const int r = std::system(show ? "busctl --user call sm.puri.OSK0 /sm/puri/OSK0 sm.puri.OSK0 SetVisible b true >/dev/null 2>&1 &"
                     : "busctl --user call sm.puri.OSK0 /sm/puri/OSK0 sm.puri.OSK0 SetVisible b false >/dev/null 2>&1 &");
    (void)r;
#else
    (void)show;
#endif
}

} // namespace t8::platform
