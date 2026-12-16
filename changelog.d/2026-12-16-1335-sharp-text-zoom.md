## Sharp picture on the Pi: a Wayland window at the screen's own pixels

- On Linux under Wayland (the Pi desktop) TR-Brick now opens a Wayland window instead of an X11 one through XWayland.
  With a fractional desktop scale (sem's Pi: 125 %) the compositor used to stretch the X11 window's 1024 x 576
  picture to 1280 x 720 (blurry); the Wayland window is drawn at the real 1280 x 720 pixels (fractional-scale
  protocol, SDL 2.28+). If Wayland does not start, X11 is used; `TRB_X11=1` forces X11.
- The offscreen target may now have a fractional scale (1.25), so it is exactly the window's pixels.
- At a scale that is not a whole number, glyphs and pictures are moved to whole real pixels before drawing, so the
  texture filter no longer smears them; plain shapes stay where they were.
- Touch layout on Linux: SDL's text input stays off (its own keyboard types), so the system keyboard does not also
  come up over it under Wayland. A USB keyboard still sends keys (Backspace, arrows, shortcuts) but no letters there.
