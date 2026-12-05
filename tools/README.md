# Font pipeline

Source files live in `assets/fonts/`: static TTF instances of **Atkinson
Hyperlegible Next** (Regular 400, Bold 700), instantiated from Google
Fonts' variable font. Generated Adafruit_GFX headers live in
`include/Fonts/`.

## Regenerating a header (primary path: official `fontconvert`)

1. Build the tool once (needs FreeType dev headers — `apt install
   libfreetype6-dev` or equivalent):

   ```sh
   cd tools/fontconvert && make
   ```

2. Run it against a TTF at a given size. **Note:** `fontconvert`'s `size`
   argument is points at a hardcoded 141 DPI, i.e. pixel height ≈ size ×
   1.958 — it is *not* a pixel size, unlike Pillow/most tools. Always
   check the actual rendered width/height against your layout budget
   rather than assuming the number means pixels.

   ```sh
   tools/fontconvert/fontconvert assets/fonts/AtkinsonHyperlegibleNext-Bold.ttf 15 32 255 \
       > include/Fonts/AtkinsonHyperlegibleNext_Bold15pt7b.h
   ```

   Default glyph range is ASCII 0x20–0x7E (space through `~`); pass
   `[first] [last]` to narrow or widen it -- **as decimal, not `0x..`
   hex**. `fontconvert.c` reads them with `atoi()`, which stops at the
   first non-digit, so `0x20`/`0xB0` silently parse as `0`. This
   project's headers use `32 255` (0x20–0xFF: ASCII + the full Latin-1
   Supplement block) rather than the tool's default 0x7E cutoff, for two
   things the default range is missing: the degree sign (°, U+00B0,
   needed for temperatures) and accented Latin letters (é, ñ, ü, ...,
   needed for names and other text that isn't plain ASCII) — both easy to
   miss since the tool doesn't error on an out-of-range character, it
   just emits an empty glyph for it.

   A second gotcha from widening the range: `fontconvert.c` names its
   own output identifiers `..pt7b` only when `last <= 0x7F`; past that it
   switches to `..pt8b` (e.g. `AtkinsonHyperlegibleNext_Bold15pt8b`),
   which won't match this project's `pt7b` filenames/`#include`s. Fix
   with a global rename after generating:

   ```sh
   sed -i 's/pt8b/pt7b/g' include/Fonts/AtkinsonHyperlegibleNext_Bold15pt7b.h
   ```

3. The raw tool output has no header guard, and TFT_eSPI (which this
   project uses -- see the "Why Seeed_GFX" section of the top-level
   README) defines its own `GFXfont`/`GFXglyph` structs internally
   (`Fonts/GFXFF/gfxfont.h`, gated by `LOAD_GFXFF`, which is on for this
   board). So prepend only a guard, **not** `#include <Adafruit_GFX.h>`
   -- that header doesn't exist in this project and including it is a
   build error waiting to happen (hit exactly that the first time these
   fonts were wired into `main.cpp`):

   ```c
   #pragma once
   ```

## Current fonts and what uses them

| File | Used for |
|---|---|
| `Bold15pt7b` | Header: "Today is &lt;Weekday&gt;"; Schedule column header ("Schedule for &lt;date&gt;") |
| `Bold20pt7b` | Current temperature; current-conditions description when it fits on one line; WiFi setup/saving screens |
| `Bold16pt7b` | Current-conditions description when it doesn't fit on one line at 20pt (largest bold size where every condition wraps to at most two lines in the 288px column) |
| `Bold10pt7b` | Time column in the schedule |
| `Bold8pt7b` | Outlook period labels ("Tonight", "Tomorrow", "Tomorrow Night") |
| `Regular13pt7b` | WiFi setup/saving screens' body text (full-screen, not the 320px column) |
| `Regular12pt7b` | Outlook period descriptions (Tonight/Tomorrow/Tomorrow Night conditions) |
| `Regular10pt7b` | Indoor temp/humidity reading ("72°F · 48% Inside"); Hi/Lo lines; outlook period descriptions too wide for 12pt; event names in the schedule |
| `Regular7pt7b` | Footer/small print; the three outlook period descriptions too wide for 10pt |

The 15pt header size and the indoor-reading line were chosen by
measuring actual rendered width (summing each glyph's `xAdvance` — no
kerning, since this format doesn't carry kerning) against the relevant
column budget (320px left, 448px right); see the PR/commit that added
them for the exact search. The other sizes are reasonable starting
points chosen through the DPI conversion above, **not individually re-verified against real
strings** — check these on actual hardware before trusting them for
anything layout-critical.

## If the variable font needs a specific weight

Google Fonts ships Atkinson Hyperlegible Next only as a variable font
(`AtkinsonHyperlegibleNext[wght].ttf`). `fontconvert`/FreeType loads a
variable font's *default* named instance only — it has no CLI for
selecting a weight axis. Instantiate a static weight first with
`fonttools` (`pip install fonttools`):

```sh
python3 -m fontTools.varLib.instancer --update-name-table \
    -o AtkinsonHyperlegibleNext-Bold.ttf \
    "AtkinsonHyperlegibleNext[wght].ttf" wght=700
```

(`wght=400` for Regular.) `--update-name-table` fixes the family/subfamily
name records so the static file correctly reports itself as "Bold"/
"Regular" rather than inheriting the source's default name.

## Fallback: `fontconvert_pillow_fallback.py`

A from-scratch Python reimplementation of the same GFXfont output format,
using Pillow instead of linking FreeType directly. Only needed in an
environment with no FreeType dev headers and no way to install one (no
`pkg-config freetype2`, no `libfreetype-dev`/`freetype2.pc`). Kept for
that case; prefer the real `fontconvert` when available, since it's the
tool the rest of the Adafruit_GFX ecosystem is built and tested against.

```sh
python3 fontconvert_pillow_fallback.py FONT.ttf SIZE NAME -o out.h
```

Here `SIZE` *is* a literal pixel size (Pillow convention) — not the same
units as the official tool above. Don't mix the two conventions when
comparing sizes across runs.

## Other vendored code: `src/qrcodegen.{c,h}`

The WiFi-setup QR code (`render.cpp`'s `drawQRCode`) uses
[nayuki/QR-Code-generator](https://github.com/nayuki/QR-Code-generator)'s
C implementation, vendored directly into `src/` rather than pulled via
`lib_deps` — it isn't packaged as an Arduino/PlatformIO library (no
`library.json`/`library.properties`, not in either registry), so there's
nothing for `lib_deps` to fetch.

This was a deliberate choice over the more commonly-recommended
`ricmoo/QRCode` (the one that *is* in the Arduino Library registry):
`ricmoo/QRCode` is itself a fork of this same Nayuki code from 2017,
with no real changes since 2020 and only ever one tagged release
(`v0.0.1`) — while Nayuki's own upstream is still actively maintained
(touched as recently as Sept 2024) and is explicitly designed for
embedded use: no dynamic allocation anywhere in `qrcodegen.c` (verified
by grep, not assumed), two files, MIT licensed. Pick the more-maintained
original over a frozen derivative when there's no other reason to
prefer the derivative.

To update: re-download `c/qrcodegen.{c,h}` from that repo's `master`
branch over the vendored copies — they're unmodified (no local patches),
so a straight overwrite is safe. The API (`qrcodegen_encodeText()`,
`qrcodegen_getSize()`, `qrcodegen_getModule()`, the
`qrcodegen_BUFFER_LEN_FOR_VERSION()` macro) has been stable for years;
nothing in `render.cpp` should need to change alongside an update
unless Nayuki's own changelog says otherwise.

## reTerminal E1003 sizes

The E1003 (1872×1404) uses the same layout scaled by 7/3, so each font
above has a larger twin, generated the same way at the E1001 size × 7/3
**rounded down** (so text can only get relatively narrower, never
overflow a column budget measured on the E1001): Bold 8→18, 10→23,
15→35, 16→37, 20→46; Regular 7→16, 10→23, 12→28, 13→30. `src/fonts.h`
picks the right set per board -- code refers to fonts by their E1001
size (`FONT_BOLD_15`, ...).
