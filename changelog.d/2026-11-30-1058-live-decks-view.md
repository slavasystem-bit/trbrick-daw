## LIVE: two decks, now and next (VIEW: DECKS)

Part 2 of the live decks (approved mockup `/mnt/project-files/mockups/live_decks/`).

- Under the scene pads: **VIEW: ONE | DECKS** (remembered in `ui_settings.cfg`, `decks=`). DECKS replaces the grid and the lanes with
  two decks (`ui_desktop/DeckPanel`): **A · NOW** (the scene that plays: playhead, loop bar, `BAR n / m · LOOP k`) and
  **B · NEXT** (the next scene, silent; `< >` pick it, `kit ... loading...` while its kit is read, **GO > B**). The deck in the
  amber EDITING frame is drawn by the normal SequencerPanel; the other one is a picture, a click on it moves the frame.
- A click on a pad puts the scene on deck B (a double click still opens it). Pads show **A** and **B** (teal outline).
- **GO** / key **G**: the usual quantized launch of deck B (again = cancel); when the kit of B is still being read, GO waits for it
  (`AppState::deckGoWaiting`). After the launch lands deck B becomes deck A and B moves on to the next scene number.
- Deck B is the existing "open apart" state (editor on B, player pinned to A), so the instrument block and REC follow the EDITING
  frame. The LIVE panel always plays deck A (`ArmedScene` returns the playing scene in DECKS; the panel says DECK A). Space starts
  deck A also while B is edited. Nothing new in the project file.
- Selftest: pad click, editing B, the LIVE panel on A, GO / cancel, a waiting GO follows a new B, landing from step 1, B moves on,
  stopped GO, Space starts A, decks off as before.
