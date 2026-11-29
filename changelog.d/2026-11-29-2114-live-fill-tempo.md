## Fix: LIVE sample fills and own transitions play in the project tempo

- A fill sample (FILL in SMPL mode) and an own transition (RISER > MINE, or a brick's own transition) used to play at
  their recorded speed, so a sample made at another tempo drifted off the beat although it started on the grid.
  Now they are sped up / slowed down to the project tempo: exactly project / file tempo when the file name has one
  ("90 bpm"), otherwise to the nearest whole number of beats (fills: 1/2 beat .. 16 beats; transitions: the build to
  their peak, 1 .. 32 beats). Like the sampler's tempo fit, the pitch moves with the speed.
- An own transition still lands its peak on the DROP bar; when there is too little time it now enters part-way
  through in tempo instead of speeding up. The built-in risers and impacts are unchanged.
