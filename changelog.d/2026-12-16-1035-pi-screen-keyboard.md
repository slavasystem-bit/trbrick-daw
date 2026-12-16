## Pi: a keyboard on the screen for text fields

- The touch layout draws its own big keyboard along the bottom while a text field is typed in (a project name,
  a search ...): letters, digits, SHIFT, DEL, SPACE, CANCEL, DONE (`src/ui_desktop/TouchKeyboard.h`). Its taps are taken
  in main's event loop before ImGui, so they never count as a click outside a dialog. On the Pi the system keyboard
  (squeekboard) opened behind the full-screen window.
- The desktop layout on Linux asks squeekboard to show itself over D-Bus instead (`src/platform/ScreenKeyboard.h`).
  macOS: unchanged.
