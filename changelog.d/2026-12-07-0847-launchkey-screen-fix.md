## Launchkey screen: knob values instead of 0, the picture stays

- Mac test with a real Launchkey Mini MK4 (2026-12-07): turning a knob showed 0 on the screen, the curve picture only flashed
  now and then. The text messages put a "show" flag into bit 6 of the field byte, which the Novation reference does not define:
  the Launchkey dropped the text and showed its own raw value (0 in relative mode). Now like launchkey-sdk and the reference:
  configure the arrangement (again before each write, with the device's own auto screen off), fill the plain fields, then
  bring the target up with configure 7Fh.
- The person asked that the picture stay until a knob of another group is turned: pictures now go to the stationary screen
  (the global temporary one disappears after the device's timeout) and stay there until another knob group draws its picture,
  another instrument is selected or the pad page changes; then the screen at rest comes back. A knob with a picture no longer
  brings up its own text screen over it (the picture's top line has the value).
- Self-check: "every shipped kit folder is described" failed on the person's Mac because the launcher keeps kits the person
  added to `kits/` themselves. A kit folder without a description now fails only on GitHub (`CI` set, the folder holds just
  the shipped kits); on a Mac it is listed as an INFO line.
- Review of #101: another instrument or the pad page right after a knob picture no longer brings the old picture back
  (a waiting or repeated picture of the old instrument is dropped), and the screen at rest written while a knob screen was up
  is brought up once it is gone.
- SIMPLE / COMPLEX melodic random: the first note was meant to be always on the one but was capped at 95 %, so the
  self-check "first note on the one" failed about one run in twenty (seen on GitHub's Mac job). It is on the one now.
