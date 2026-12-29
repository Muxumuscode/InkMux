# InkMux

<p align="center">
  <img src="./docs/images/inkmux-lilygo-t5.jpg" width="420" alt="InkMux on a LilyGo T5: Dashboard Home with a book cover, reading time, time left, progress and a row of shortcuts" /><br/>
  <em>InkMux on the LilyGo T5-4.7 S3 Pro Lite</em>
</p>

> **InkMux is an e-reader firmware built on [CrossInk](https://github.com/uxjulia/CrossInk).** It started as a port of
> CrossInk to the LilyGo T5-4.7 S3 Pro Lite and grew a reading companion, MiniMux, that answers questions about the
> book you're reading and remembers the story for you.
> It was called CrossMux until 2026-12-24, renamed so it is not confused with the unrelated
> [0x1abin/crossmux](https://github.com/0x1abin/crossmux).
>
> InkMux is not an official CrossInk release and is not supported by the CrossInk or CrossPoint maintainers, so
> please don't report InkMux issues to them. Everything below the line is CrossInk's own README, without
> its photos, which show a different reader.

## Why InkMux exists

I love CrossInk. Its typography, reading stats and attention to detail are why I wanted it on a bigger screen, so
InkMux began as CrossInk on the LilyGo T5's 4.7-inch, 540x960 panel.

Then came the thing an e-reader doesn't do: help you read. Long series have dozens of characters, books get put down
for a week, and a dense page sometimes needs explaining. A phone could answer, but you'd have to leave the book. So
InkMux adds **MiniMux**, a companion that works from inside the reader, never spoils what's ahead, and keeps a running
memory of each book so you can pick it back up.

InkMux stays close to CrossInk on purpose: the reading engine, fonts and stats are CrossInk's, and each CrossInk
release is merged in (currently based on CrossInk v2.1.0).

## What's different from CrossInk

| | CrossInk | InkMux |
|---|---|---|
| Devices | Xteink X3/X4 family, Seeed Sticky, EEGO A4, BOOX Picco | The same, plus the **LilyGo T5-4.7 S3 Pro Lite** (the main target) and the Metalio E-Ink 4 Plus (built, not yet tried on a reader) |
| Reading companion | None | **MiniMux**: ask about the page, the story so far, who's who, a *Previously* page |
| Book ratings | None | Rate a book (*Loved it* to *Didn't finish it*), hearts in the Library, "where did you read it?" when marking a book finished |
| Reading Stats | Device and all-device stats | Adds a **Year in Reading** page |
| T5 hardware | Not supported | Touch, Home key, side-key navigation, frontlight, battery gauge, deep-sleep fixes |
| T5 extras | | Dashboard dock and lifetime totals, *Reading Strip* sleep screen, Battery page, power off on timeout, safe mode, a Game Boy player in its own slot (InkMux Games) |
| Updates (T5) | CrossInk releases | [InkMux releases](https://github.com/Muxumuscode/InkMux/releases) |
| Languages | CrossInk's translations | Same, with every InkMux screen in Spanish too |

## MiniMux, the reading companion

From the reader's menu (**More > Ask MiniMux**), from Home, or from any shortcut:

- **Quick questions:** *What's going on?*, *Explain this page* and *Who are these characters?*, plus your own typed
  question and follow-ups (*Ask more*). MiniMux sees the text up to your page and nothing after it.
- **The story so far:** a spoiler-safe recap of each book, with the people and the places and things met so far.
  It's built from the chapters you finish, a little at each sleep, or all at once with *Catch up this book*.
- **Previously:** open a book after time away (3 hours by default) and the recap and *this chapter so far* come up
  before the page.
- **Offline first:** the story, *What's going on?* and *Who are these characters?* answer from the saved memory with
  no Wi-Fi. A network question takes the reader's Wi-Fi for a few seconds and returns to the same page.
- **In your language:** answers and the story follow the device's language (English or Spanish), or Settings >
  MiniMux > Answer Language.

### Set it up with your own OpenRouter key

MiniMux needs an [OpenRouter](https://openrouter.ai) API key. Nothing else to run, and no account with me.

1. On openrouter.ai, add credit and create a key. Give it a monthly limit (a few dollars is plenty).
2. On the reader, open **File Transfer**, go to the web address it shows from a phone or computer, open
   **Settings**, and paste the key under **MiniMux > OpenRouter Key**. The key is never shown on the reader, and
   the web page only shows whether one is set.
3. On the reader, **Settings > MiniMux > Check Key** confirms OpenRouter takes it and shows what's left on it.

**Cost.** The default model, Gemini 2.5 Flash Lite, costs less than a tenth of a cent a question and a few cents to
read a whole novel into the story memory. *Show Cost* puts each answer's cost under it, and MiniMux Status shows
today's and this month's spend. Settings > MiniMux > Model can switch to Gemini 3.1 Flash Lite, and *Other Model* on the
web page takes any OpenRouter model id. If OpenRouter withdraws one of the two built-in models, the other one answers.

**Privacy.** The text before your position (about 12 KB for a question, the finished chapters for the story) goes to
OpenRouter and the model's provider. The story memory and your answers stay on the SD card. The reader doesn't check
server certificates yet, which is one more reason to give the key a limit.

## Works with

- **[Bugout Kit](https://github.com/Muxumuscode/Bugout-Kit)**, an offline emergency kit for PCs, Android phones and a USB drive. Its emergency
  cards (English and Spanish) and emergency numbers can be read on the T5 with no network and no AI. This came after
  v2.1.0.1, so until the next release it needs a build from source. On the reader,
  **Bugout > Update Cards** gets the cards of the newest Bugout Kit release over Wi-Fi. With no internet, **Tools > Update my reader** in Bugout
  Kit on a PC puts them on by USB cable or SD card. The reader checks every file and changes the whole set, or keeps the one it has.
  No doctor has reviewed the cards.

  <img src="./docs/images/bugout-card-t5.jpg" width="300" alt="A Bugout Kit emergency card on a LilyGo T5: Hypothermia, step 1 of 5, with the note that no doctor has reviewed the cards" />

- **[The MiniMux gadget](https://github.com/Muxumuscode/minimux)**, a pocket voice assistant you build yourself. It shares its name and its idea with
  the reading companion above, but they are separate: InkMux doesn't need the gadget.

Everything else I'm building is on [projects.maxmetrics.org](https://projects.maxmetrics.org).

## How it's tested

- **Every change is checked automatically** before it is merged: the firmware is built, the code is analysed for mistakes, and the firmware update and
  recovery code is tested, because a bad update can lock you out of a reader.
- **The emergency cards are cross-checked with Bugout Kit:** the same question must bring up the same card on the reader as in Bugout Kit's own app.
- **More than 50 tests of InkMux's own features:** the reading companion, reading aloud, and updates. They come on top of the large test suite that CrossInk brings.
- **A real reader has the last word.** Releases for the T5 are used on a LilyGo T5 first. Anything that has not run on real hardware is marked
  that way on this page.

## Builds

- **InkMux** (`pio run -e lilygo`): the public T5 firmware, with MiniMux on your OpenRouter key.
- **InkMux Prime** (`pio run -e lilygo-prime`): my personal build. With its setup file on the SD card, MiniMux talks
  to my own assistant service instead, which adds library and ratings sync and "what should I read next?" from the
  whole library. Without that file it works like the public build.
- **Xteink X3/X4** (`pio run -e default`): the same code builds for the X3/X4 with MiniMux on a key (97% of the app
  slot). It has not been run on an X4 yet, there is no InkMux release file for it, and its *Check for Updates* still
  points to CrossInk's releases, which would replace InkMux with plain CrossInk.

Prebuilt T5 firmware: [Releases](https://github.com/Muxumuscode/InkMux/releases). Build and setup notes:
[docs/development/lilygo-t5s3.md](./docs/development/lilygo-t5s3.md). What's next: [docs/BACKLOG.md](./docs/BACKLOG.md).

### What InkMux adds on the T5

- A `lilygo` build target for the T5-4.7 S3 Pro Lite: 540x960 16-gray e-paper, GT911 touch, capacitive Home key,
  frontlight, RTC, and battery gauge.
- Home themes sized for the T5's taller screen, and a Dashboard with lifetime totals and a dock of shortcut icons
  along the bottom (Library, Saved Items, Reading Stats, File Transfer, Settings).
- Button-only navigation with the T5's two side keys: tap BOOT to move up, tap IO48 to move down, hold IO48 to
  select. On Dashboard Home the keys move across the shortcut dock. Holding BOOT sleeps and the Home key goes back.
- Controls and Quick Actions name the keys as printed on the case (BOOT, IO48). In books, BOOT pages back and IO48
  pages forward by default, and pressing both together is an assignable combo (screenshot by default).
- A `Custom + Reading Strip` sleep screen: your sleep image across the top, with the current book's progress,
  time left, and chapter underneath.
- A Battery page with live fuel-gauge readings, an option to power off instead of sleeping when the timer runs out,
  and safe mode (hold IO48 and press BOOT to wake) for recovering from a bad setting or plugin.
- **Games** on Home: InkMux Games, a separate Game Boy player in its own 3.4 MB slot, updatable from the SD card.
- T5 deep-sleep and frontlight fixes, carried in [Muxumuscode/freeink-sdk](https://github.com/Muxumuscode/freeink-sdk/tree/t5s3-hw-port) (`t5s3-hw-port`).
- USB developer tools in `scripts/lilygo/`.

### Credits

InkMux is a thin layer on top of a lot of other people's work. Thank you to:

- **[Julia Nguyen (uxjulia)](https://github.com/uxjulia)** for [CrossInk](https://github.com/uxjulia/CrossInk), the reader this is all built on.
- **[Dave Allie](https://github.com/daveallie)** and the [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader) contributors, for the firmware CrossInk grew from.
- **[jetaudio (Hoang Manh Linh)](https://github.com/jetaudio)** for [Aurora](https://github.com/jetaudio/crosspoint-aurora), the first CrossPoint port to the LilyGo T5 S3. The T5 deep-sleep power fixes, frontlight dimming, and board findings in InkMux are ported from Aurora's work.
- The **[FreeInk SDK](https://github.com/Free-Ink/freeink-sdk)** contributors, for the T5 S3 board support, display driver, and hardware layer.
- **[ShallowGreen123](https://github.com/ShallowGreen123/t5s3-reader)** for the T5 S3 reference port the SDK's board support follows.
- **[LovyanGFX](https://github.com/lovyan03/LovyanGFX)** and **[M5Stack's M5GFX](https://github.com/m5stack/M5GFX)**, which drive the T5's parallel e-paper panel.
- **[mikstraz](https://github.com/mikstraz/Zentalio)** for reading aloud on the Metalio E-Ink 4 Plus (Zentalio, MIT), with **NanoVoice.cpp**, **Inflect
  Atom** and **ggml**; see `licenses/read-aloud.txt`.
- **[glaucon1984](https://github.com/glaucon1984/crossink-xray)** for the port to the Metalio E-Ink 4 Plus and the X-Ray cards, **CrossPoint Reader**'s
  Metalio contributors before it, and **[CloudZao](https://github.com/CloudZao/Metalio-E-INK4-Plus)** for publishing the reader's own firmware.
- **[LILYGO](https://github.com/Xinyuan-LilyGO)** for the T5 S3 hardware and its published schematics and examples.

InkMux keeps CrossInk's MIT license.

---

> **This is a personal fork of [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader)** with a focus on improved fonts and minimal reading stats.

### Supported Devices

- Xteink X3
- Xteink X4
- Xteink X4 Pro
- Xteink X4 Classic
- Seeed Studio Sticky
- EEGO Reader A4
- BOOX Picco

## What's different in this fork

My goal with this fork was to maintain the core Crosspoint firmware while integrating my preferred typography and some lightweight reading statistics. I’ve focused on keeping the underlying system stable while layering in a few "nice-to-have" features and UI refinements along the way.

### Highlights

- Editable SD language files with persistent caching. See [language setup and translation instructions](docs/languages.md).
- New reader fonts: Lexend Deca and Bitter.
- Music notation and selected supplemental Unicode glyph support to be able to render Project Hail Mary accurately.
- Added a custom `Minimal` theme and sleep screen option for the minimalists out there.
- Added a custom `Dashboard` theme and sleep screen option for reading stats enthusiasts.
- Reader font sizes: 10 to 16 pt built in on Xteink X3/X4. X4 Classic, X4 Pro, Sticky, and EEGO A4 use scalable fonts with 1 pt steps from 8 to 22 pt.
- Added ~~strikethrough~~ support.
- Made <u>underlines</u> thicker for better visibility.
- Added support for `<hr>` section breaks.
- Added support for "redaction" style rendering.
- Added improved support for tables with simple markup.
- Added ability to add bookmarks.
- Added ability to remap front buttons that only applies in the reader.
- Added Focus Reading and Guide Dots as optional reader modes.
- Added Force Paragraph Indents for books that render as one giant wall of text.
- Added ability to pin a sleep image as a favorite. The favorited image will always be displayed when your sleep settings are set to `Custom` or `Cover + Custom` (when no cover is available).
- Added more in-reader control remapping options for side buttons, short power button clicks, and long-press menu actions, and more.
- Added ability to mark a book as finished from the in-book menu. A pop-up will also display once 99% of the book is reached. This status allows tracking of total books read.
- Added ability to move finished books to "Read" folder.
- In-book menu to quickly adjust reader options without having to exit the book.
- Reading stats: total books read, total reading time, number of sessions, pages turned, average session time, pages turned per minute. You can also set your reading stats as your sleep screen.
- All-time reading stats [syncing](./docs/reading-stats-sync.md) between two CrossInk devices.
- Reading [progress sync](./docs/nearby-position-sync.md) between two CrossInk devices.
- Added customizable Auto Page Turn Interval (anything between 5-120 seconds).
- A Library screen that lists every book on the SD card, with search, sorting, and a list or cover grid view for recently opened books.
- To view a more detailed list for each version, visit the [releases](https://github.com/uxjulia/CrossInk/releases) page to read release notes.

---

### Reader Fonts

The default fonts have been replaced with Lexend Deca and Bitter. These fonts have been chosen specifically to improve reading fluency and e-ink performance. These 'sturdier' typefaces feature uniform stroke weights and open geometries, allowing the X4/X3 to render crisp, high-contrast text with font-aliasing on while significantly reducing ghosting and artifacts.

- [Lexend Deca](https://fonts.google.com/specimen/Lexend+Deca) - A research-backed sans-serif typeface designed to improve reading fluency. Lexend was engineered based on the theory that reading issues are often a design problem (visual crowding) rather than a cognitive one.
- [Bitter](https://fonts.google.com/specimen/Bitter) - A "contemporary" slab serif typeface for text, it is specially designed for comfortably reading on digital screens. The consistent stroke weight of Bitter helps it render particularly well on e-ink devices. The medium weight has been chosen specifically for improved rendering on the X4/X3.

The UI now uses [Inter](https://fonts.google.com/specimen/Inter) as the display font which has improved readability at smaller sizes.

### Music and Supplemental Glyphs

- Built-in reader fonts include music notation, selected Cyrillic glyphs, and the Project Hail Mary CJK fallback ranges. Additional SD-card fonts retain emoji fallback support.

---

### Font Sizes

- Xteink X3 and X4: built-in reader font sizes are 10 pt, 12 pt, 14 pt, and 16 pt.
- X4 Classic, X4 Pro, Sticky, and EEGO A4: Lexend Deca and Bitter are scalable, so you can pick any size from 8 pt to 22 pt in 1 pt steps.

See [SD Card Fonts](./docs/sd-card-fonts.md) for installing additional font families and size ranges.

---

### Reader features

Reader Options, Focus Reading, Guide Dots, Force Paragraph Indents, reading stats, and finished-book behavior are documented in [Reader Features](./docs/reader-features.md).

### Custom button actions

CrossInk adds configurable button shortcuts.

See [Controls](./docs/controls.md) for the full action list and defaults.

---

## Tips for the best reading experience

CrossInk runs on a small, low-power chip with limited memory (especially on the Xteink X3 and X4), so very large folders or complex EPUBs can be slower than they would be on a phone, tablet, or computer.

- Keep folders under about 200 files. For the smoothest browsing, aim for 50-100 files per folder.
- Having 1000+ books on the SD card is fine if they are split into smaller folders, such as by author, series, genre, or read/unread status.
- Avoid putting every book in the SD card root. The file browser has to scan and sort the current folder before it can show it.
- Text-first EPUBs are the best fit. Large image-heavy EPUBs, scanned books, comics, and omnibus files with thousands of sections may load slowly or fail under memory pressure.
- As a rough target, EPUBs under 20 MB tend to work the best. Files over 50 MB may still work, but they are more likely to be slow or memory-sensitive, especially if they contain many large images.
- If an EPUB is unusually slow, try [optimizing](./docs/webserver.md#epub-optimization) it with the built-in web optimizer (via File Transfer) before copying it to the SD card: remove unused high-resolution images, split very large omnibus files, and avoid embedding multiple full font families when possible.
- Use a reliable SD card and leave some free space. CrossInk stores settings, reading progress, cache files, stats, and generated book data on the card.

---

## Installation

The fastest way to install CrossInk is with Inky, CrossInk's web companion app: https://inky.crossink.dev/#flash-tools. Connect your reader to your computer with a USB cable and follow the steps on the page.

You can also download a `firmware-*.bin` file from the [releases page](https://github.com/uxjulia/CrossInk/releases) and flash it with the web installer or the command line.

See [Installation](./docs/installation.md) for step-by-step flashing and revert instructions.

---

## Guides & Documentation

Visit [https://www.crossink.dev](https://www.crossink.dev) for user guides.
Start with the [User Guide](./docs/user-guide.md), or see [Plugins](./docs/sd-plugins.md)
for installing and using extensions. Plugin authors can use the separate
[Plugin Development Guide](./docs/development/plugin-development.md).

---

## Development quick start

CrossInk uses PlatformIO for building and flashing firmware. See [Getting Started](./docs/development/getting-started.md) for prerequisites, clone setup, and validation commands.

### Nix/NixOS

Nix/NixOS users can enter the development shell with either `nix develop` (flakes) or `nix-shell`:

```bash
nix develop -f nix
# or
nix-shell nix
```

To flash a connected device, enable PlatformIO's udev rules in your NixOS configuration:

```nix
services.udev.packages = with pkgs; [ platformio-core.udev ];
```

After rebuilding the system configuration, reconnect the device or reload udev rules.

### Build / flash / monitor

Connect your device to your computer via a USB cable. Before the first build, initialize the repository's submodules (including `freeink-sdk`):

```sh
git submodule update --init --recursive
```

Then flash the firmware using the correct environment for the device. The `default` environment is for the X3/X4 devices. The ESP32-S3 readers have their own named environments. EEGO A4 uses `eego_a4` (production) and `eego_a4-debug` (debug); see the [EEGO A4 build and hardware guide](docs/development/eego-a4-hardware.md).

```sh
pio run -e default --target upload
```

If PlatformIO reports `PackageException: Can not create a symbolic link for freeink-sdk/libs/hardware/BatteryMonitor, not a directory`, the `freeink-sdk` submodule is not initialized. Run the submodule command above and retry.

See [Testing and Debugging](./docs/development/testing-debugging.md) for serial logging, simulator checks, static analysis, and bug-report guidance.

---

## Notice on Contributions

This repository does not accept pull requests. Feature requests may be opened in [discussions](https://github.com/uxjulia/CrossInk/discussions), but major features requiring ongoing support should be directed upstream to [CrossPoint](https://github.com/crosspoint-reader/crosspoint-reader).

---

If you'd like to show some love and support ongoing development, please consider supporting me on Ko-fi.

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/Q5Q01M6S7)
