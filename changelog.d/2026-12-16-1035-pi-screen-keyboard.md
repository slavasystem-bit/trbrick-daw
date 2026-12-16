## Pi: the on-screen keyboard comes up for text fields

- Typing a project name (or any text field) on the Pi touch screen asks squeekboard to show itself over D-Bus
  (`sm.puri.OSK0 SetVisible`) and puts it away after (`src/platform/ScreenKeyboard.h`, Linux only). TR-Brick runs
  as an X11 window there, so the keyboard did not come up by itself. macOS: unchanged.
