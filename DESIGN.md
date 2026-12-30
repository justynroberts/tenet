# Tenet design notes

- **Palette:** peat ground `#241C15`, bone text `#EDE8D9`. Ember `#FC984C` is oscillator A, lagoon `#67D2CC` is oscillator B, heather `#E3A0CE` is oscillator C, sap `#BBE26E` is modulation and the pattern. The Day theme takes the same roles darker.
- **Typeface:** Sometype Mono, one family throughout.
- **Grid:** one fixed 1180 x 760 panel, scaled as a whole, with two pages under one header: Sound (four ruled bands, three equal oscillator panels on top) and Pattern (list, grid, settings). Each page's tab carries its own browser, so sound and pattern are always chosen apart. No cards, no shadows.
- **Logo:** the N in the middle of the name, cut from two sawteeth. The second tooth is the first one turned 180 degrees, so the mark, like the word, is the same from either end. `assets/logo.svg` is the mark, `assets/icon.svg` the app icon.
- **Drawn shapes:** an LFO on a Draw shape is edited on its own picture: 16 points, a lifted ground every fourth, square handles. Filter, envelope, LFO and warp pictures all call the engine's own functions.
- **Recognisable idea:** every parameter is a ledger row, every wavetable a flat ribbon map.
- **Wavetable page:** a third page under the same header, reached from the pencil beside a table name and left with Esc. Three ruled bands, top to bottom in the order sound is made: frames (a strip of thumbnails, the chosen one ruled in the oscillator's colour), wave (drawn by hand), harmonics (64 bars, a lifted ground every sixteenth). Actions are plain bordered words in a row at the right of each band's title, never icons. The page takes the colour of the oscillator it is editing.
- **Moved LFO points:** Shift-drag moves a point in time. Handles are drawn where the points really are, so an uneven shape looks uneven.
- **Two filters:** tabs, as the envelopes and LFOs have, in the same band. The tab you are not on is underlined while its filter is on, and its curve stays in the picture, faint. Filter 2 has its joining switch where filter 1 has Drive, so the rows do not move between tabs.
