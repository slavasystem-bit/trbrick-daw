## Fix: LIVE sample fills and own transitions play in the project tempo

- A fill sample (FILL in SMPL mode) and an own transition (RISER > MINE, or a brick's own transition) used to play at
  their recorded speed, so a sample made at another tempo drifted off the beat although it started on the grid.
  Now they are sped up / slowed down to the project tempo: project / file tempo when the file name has one
  ("90 bpm"; half or double the project tempo counts as the same tempo). A fill without a tempo in its name is fitted
  to the nearest whole number of beats (1/2 .. 16) only when that moves it by 2 semitones at most; an own transition
  without one keeps its native speed. Like the sampler's tempo fit, the pitch moves with the speed. The tempo in the
  name is read when the sample is loaded, never on the audio thread.
- An own transition still lands its peak on the DROP bar; when there is too little time, one fitted to the tempo enters part-way
  through in tempo instead of speeding up. The built-in risers and impacts are unchanged.
