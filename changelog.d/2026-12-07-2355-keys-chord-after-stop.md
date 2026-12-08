## MIDI keys: a chord key right after Stop no longer fires on the next Play

- Review of #114: a chord key through PLAY is queued only while the loop plays (the frame after Stop is dropped), and no audition
  without a sequencer is started that nothing releases.
