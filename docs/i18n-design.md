# The menus in other languages

The app's menus, messages, setup screens, the arena's results and the words the remaster writes on the game's picture
(the title's modes, the map's stage, the HUD's FINAL) are in 13 languages, as Virtua Fighter 1, 2 and 3 Recomp's:
English, Korean, Japanese, Simplified and Traditional Chinese, Spanish, Brazilian Portuguese, French, Russian, German,
Italian, Polish and Turkish. Top menu, Language: Auto (the system's) or one of them, changed at once; `settings.ini`
keeps it (`language=auto|en|ko|ja|zh-Hans|zh-Hant|es|pt-BR|fr|ru|de|it|pl|tr`). `AK_LANG=<code>` (or `pseudo`)
overrides it for a run, in the app and in akrun.

The game's own messages (its black box, typed letter by letter: the shop, Janken's henchmen and Janken, Saint Nurari,
the village elder, Egle, the king, the princess) are in the same 12 languages too: below. Not translated: the words
the game draws as pictures (the map's names, the title), the ending, the game's name, the 40 Year pack's name, the
arena's places (MT ETERNAL ...), P1-P4, CPU, KO, key and button names.

## The tables (VF3 Recomp's system)

`src/host/i18n.h/.cpp` and `text.h/.cpp` are Virtua Fighter 3 Recomp's, without SDL (the app hands the system's
languages over: `tr::set_system_locales`) and without its online sentences. `src/host/lang/en.inc` lists every
string, `T(ID, "English")`, with where it's shown and how much room it has; each language has its own file with the
same IDs. A string is a whole sentence with `{name}` places; `tr::fill(tr::ID, {{"name", v}})`. A missing
translation shows the English. `tr::apply(lang)` sets the language and the letters' regional forms.

To add a string: a line in `en.inc`, the same ID in every other file (English for now if there's no translation),
then `build/bin/akrun --langtest`: every ID in every language once, the same `{places}`, every letter drawable, no
space at either end, and the words written on the picture within their room. `akrun --menu-shot
main|picture|screen|sound|controls|shader|lobby|run` with `AK_LANG=xx` draws a page in a language to look at.

## The letters (src/render/glyphs.h)

The menus are the game's own 8 x 8 capitals. What the translations need besides is made to match:

- Latin letters with marks (É Ñ Ç Ą Ł Ğ İ Ş ...): the game's own letter (from the ROM) with a mark drawn over or under
  it; ß is SS. Turkish's i is drawn İ while Turkish is on.
- Cyrillic: А В Е К М Н О Р С Т Х are the game's own letters; the rest are drawn in its style (2-pixel strokes) in
  `glyphs.cpp`.
- Chinese, Japanese, Korean: Fusion Pixel 12px Monospaced (TakWolf, OFL 1.1, `third_party/fonts`), each language in
  its region's forms, only the letters the tables use: `src/render/glyphs_cjk.h`, made by
  `python3 tools/fonts/cjk_glyphs.py` (run it after changing a Chinese, Japanese or Korean table; it fetches the fonts
  from npm into `build/fonts` once). A CJK letter is 12 wide and takes 13 dots (the game's take 9); everything that
  measures text uses `glyph::text_width`.

The GPU renderer keeps them on its font texture under the ASCII letters, 16 x 16 a glyph. Typographic quotes and dashes are drawn as the game's own ' " -.

Not reviewed by native speakers yet.

## The game's own messages (src/host/msgtext.h)

The game's 20 messages (its table in bank 7; 18-20 are one, the princess's) and the Miracle Run's princess are
`GAME_MSG_*` in the tables. English's are empty: in English the game shows its own words, the ROM's, untouched (none of
the game's text is in this repository). A translation gives each message its lines, parted by `\n` where it wants
them (else broken at spaces, and between CJK letters), at most 27 cells a line and 10 lines: a letter is a cell, a
Chinese, Japanese or Korean one two. `python3 tools/langtest/msgfit.py <code> -v` shows each message as the box will
(capitals, lines) and what doesn't fit; `akrun --langtest` checks the same (`AK_LANGTEST_MSGS=1` prints them).

How the game shows them: it still draws the box, types the letters a frame each and sounds them itself.

- The hook in `tools/akgen/patches/msgtext.patch` fires as the game opens a box (`_LABEL_7ED3_`, before it looks the
  message up). There the message is written in the language's words into the bytes the game's messages take (2965,
  from the first message's start: one message at a time, the translations being longer than the game's), encoded as
  the game's are: the box as wide as its longest line and as tall as its lines. Its pointer in the table is turned
  to it. With English on again, the game's bytes and pointers are put back and the patch is off: the game exactly
  the original.
- The game's letters (A-Z, figures, its marks; Cyrillic letters like Latin ones) are its own tiles. Every other letter
  is typed as a blank and drawn over its cell by the renderer (`build.cpp`, after the title's lettering), from the
  menus' glyphs, in the game's letters' colour: a mark in the box's blank row over or under its letter, a CJK letter
  over two cells. A message with CJK letters is a tall box: each line
  a strip two rows tall, the blank row over it wiped first as the game wipes the rows between, the letter centred in
  it, a row more at the top so the margins are even; the game's own letters there drawn too, two dots up, level with
  the CJK ones. Each is drawn once the game's pointer has passed it, while the box is still there (its corners
  the blanks the game typed, with their $10; the display on for that line).
- A second hook, where the box's tiles are written (`handleInterruptTextBoxState`), takes the box's first cell in the
  name table. That, the message open and its language go into save states and rewind (four bytes after the mode tag;
  a state from before the language byte, three): a state loaded half way through a box writes the message again in
  the language it was in and carries on, whatever language is on now.
- The game's own bytes come back as the next box opens (the patch stays on until then), never under a box being
  typed: English chosen half way through a French box, the box ends in French and the next is the game's own. A
  state loaded with no box of ours open puts them back at once (a box of the game's own may be half typed in it).
  In a Miracle Run the patch is on in every language, English too: the run's princess is the remaster's line
  (GAME_MSG_RUN_PRINCESS), sized to its lines. The messages must lie end to end in the ROM as this one's do (checked
  at load; else the translations are off), so nothing else is written over.

Japanese is the game's own: the 1986 Mark III release's 22 messages and its text
font (katakana, hiragana, ゛ ゜ and the stop, tiles $AB-$FF), read from that ROM as its code reads them, are sealed in
`src/host/jptext_sealed.h` by `tools/jptext/seal.py`, the export version's own text font the key (as the food is:
nothing in plain, no Japanese ROM needed to play). With Japanese on, each box is the 1986 one byte for byte: its
size, its lines (the voiced kana written as the kana and ゛ after it, as it wrote them), the order it types in (round
the box and back along its lines), its kana drawn over the cells from its own font, 8 dots a letter. Its 18 and 19
point at other data; the princess is its 20. A Miracle Run's princess, the remaster's line, is written in the same
kana and font (msgtext.cpp kRunPrincessJp). If the seal doesn't open (another ROM), GAME_MSG_* in ja.inc are shown.

`AK_MSG_DEBUG=1` logs each box opening; `AK_MSG_AS=N` shows message N in the next box to open, `AK_MSG_RUN=1` as in a
Miracle Run (for looking at one); akrun's `AK_LANG_AT=F:code` changes the language after frame F (a switch half way
through a box). akrun's `AK_MSG` (the trailer's own words, in English) is separate from this.
