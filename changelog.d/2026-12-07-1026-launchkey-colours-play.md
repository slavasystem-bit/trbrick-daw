## Launchkey: pads in the instruments' colours, PLAY and REC work

- Mac test of 2026-12-07: the instrument pads now light in each instrument's colour on the screen (`TrackColor`: top row red,
  yellow, pink, light blue, blue, white; bottom row green, light green, lime, violet, orange). The nearest Novation palette
  colour is sent first, then the exact colour with the reference's RGB message (`01 43 <pad> R G B`, the pad = its DAW note,
  channels 0..127: assumed, the reference prints the pad numbers as a picture). The selected pad bright, the others a fifth.
- PLAY (CC 73h) and REC (CC 75h, numbers from Ardour's Launchkey 4 driver) did nothing: PLAY now starts / stops like the PLAY
  button and Space, REC records the set to a WAV like the REC button; their lights follow (PLAY green while playing, REC red
  while recording).
