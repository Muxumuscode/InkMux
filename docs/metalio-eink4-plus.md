---
title: Metalio E-Ink 4 Plus
nav_order: 15.5
---

# Metalio E-Ink 4 Plus

Support for the Metalio E-Ink 4 Plus: ESP32-S31, 16 MB flash, 16 MB PSRAM, a 4.7" 1216×684 panel driven without a controller, FT6336U touch, warm and cool frontlight and a 4-bit microSD slot.

This is **not** the Metalio E-Ink 4 (ESP32-S3, 800×480). The two share a name and nothing else, and a build for one does not run on the other.

> **InkMux:** this page came with the port InkMux took over from
> [glaucon1984/crossink-xray](https://github.com/glaucon1984/crossink-xray) on 2026-12-27. "This port", "this build" and
> "the one reader" below are its author's. In InkMux, updates come from InkMux's own releases, versions are numbered like
> the T5's, fonts, hyphenation packs and languages are not downloaded from the author's branch, and MiniMux works by voice.
> InkMux has **not run on this reader yet**: see section 7 of [the backlog](BACKLOG.md).

## Where it comes from

The board support is CrossPoint Reader's unmerged `feat-metalio-eink4plus` branch (its pull request 4277) and the FreeInk SDK revision that branch pins (the SDK's pull request 166), re-applied by hand to CrossInk. CrossPoint's authors tried their branch on a physical unit.

The SDK's display driver for this panel, with its waveform tables, comes from the vendor's own firmware, [CloudZao/Metalio-E-INK4-Plus](https://github.com/CloudZao/Metalio-E-INK4-Plus). This build takes three more things from that firmware's later versions: the short wake-up of the panel's supply, the panel voltage the factory stores for each reader, and the page wipe the page turn animation is built on. The sections below say which is which.

**This port runs on one reader.** It was written to that reader for the first time on 2026-12-03 and has been in regular use there since: menus and settings, touch, every key, reading books, the frontlight with its swipe gestures, and KOReader progress sync over Wi-Fi. X-Ray, the USB drive and the book cover on the sleep screen were checked on it on 2026-12-05, and all three work. Firmware update from the SD card was used on it for the first time on 2026-12-06 and worked (see [Flashing](#flashing) for what it changes).

What the port brings over:

- the board itself: panel, touch, keys, frontlight, battery gauge, clock, SD card, USB drive, power-off;
- UI scaling: the interface is laid out in the same units as on the other readers and drawn 1.5 times larger, with text and many icons drawn at the panel's own resolution;
- the gray UI: outside books, text, icons and rounded corners are drawn with gray levels on their edges. This build also turns on the branch's full mode, with gray cover thumbnails and flat gray fills (see [Gray covers and fills](#gray-covers-and-fills));
- 16-level images on the sleep screen.

## What is different from the other CrossInk readers

- **Interface font.** Menus use Ubuntu at 12, 15 and 18 pt, the faces CrossPoint ships for this board, instead of CrossInk's Inter. Book fonts are unchanged.
- **Reading text size.** A given point size is physically smaller than on an X4 Pro, because the panel is denser. So scalable fonts go up to 33 pt here (22 pt elsewhere), and a reader without saved settings starts at 21 pt, which looks like 14 pt on the other readers.
- **Frontlight.** Without saved settings the warmth starts at 75, not 50; CrossPoint found 50 too cool on this board.
- **Interface size.** Without saved settings, UI Scale starts at Large.
- **Indexing.** Without saved settings, Indexing Method starts at Full Section, as on the smaller readers. Earlier builds of this port started at Incremental, which shows the chapter's page total as an estimate (marked `~`) until you reach the chapter's end; on one book the estimate was 44 pages and the chapter had 54.
- **Keys.** There is no row of four front buttons. The volume keys and the bezel's left and right keys turn pages; the bezel's home key and the touchscreen do the rest. The key above the volume keys is Select (the board calls it BOOT): it confirms in menus.
- **Keys in a book.** Every key has its own page under **Settings > Controls**, see [Keys in a book](#keys-in-a-book) below. In menus both pairs move the selection and Select confirms; that cannot be changed. The one exception is [the Library's cover grid](#the-librarys-cover-grid), where the volume keys move by a row.
- **Sleep is power-off.** Sleeping cuts power, and the power key starts the reader again from cold. The first screen after a start is drawn with a full refresh.
- **USB Drive has a Disconnect button.** While a computer holds the drive, the reader returns Home when the computer sends an eject command or the USB connection goes away. Windows' removal from the taskbar icon does neither: it unmounts the drive and leaves the link idle, which the reader cannot tell from a computer that went to sleep with the card mounted, so it kept waiting (seen on 2026-12-24 with Windows 11; Eject in Explorer's menu does send the command). From eink4plus.24 the connected screen has **Disconnect USB Drive**, the button CrossInk 2.1.0 has for the EEGO A4: tap it or press Select, confirm, and the reader detaches from the computer, finishes its writes and returns Home. On this board those screens are drawn with a full refresh. Leaving the drive when the cable is pulled, by asking the charger whether power is present as CrossInk does on the Picco, was not added: a wrong reading would end a transfer.
- **Prepare Books While Charging restarts the reader after a sync.** CrossInk prepares books only with 96 KB of internal memory free and a free block of 48 KB, the block a picture in a chapter needs too. After Sync on Sleep this board has about 95 KB free in blocks of 30 KB at most (measured on 2026-12-24), and the blocks do not join again until a restart, so every book was skipped. From eink4plus.25 the scan is then left alone: the reader finishes the sleep (sync, saves, sleep screen) and, in place of switching off, restarts into a start that only prepares books, the one CrossInk has for readers woken by a cable (`ChargePreparationRestartToken`, `SleepTrigger::PreparationRestart`). That start had 125 KB free in a block of 94 KB. With work to do it draws the sleep screen again with `Indexing`, and once more without it at the end. A sleep screen that keeps the page being read (Quick Resume, the page overlay) cannot be drawn from a fresh start and stays as it is, without the label. The power key during the work wakes the reader as it does in a cable start.
- **The `Indexing` label over 16-level pictures.** A cover or custom picture with real gray data goes to the panel in 16 levels, not through the frame buffer, and that path drew no label. The label is now drawn into the frame buffer and laid over the picture as black and white (`GfxRenderer::Gray16Overlay`).
- **Prepare Books While Charging reopens a book that runs short of memory.** Chapter work is refused with less than 96 KB free or a largest free block under 48 KB (49,152 bytes). With a book open that brings its own fonts, the largest block fell under that part-way through on this reader (44,020 and 49,140 bytes, on 2026-12-25), and the book was left there until the next sleep: one of 326 chapters stopped at chapters 262, 297, 309 and 310. Closing the book gives the memory back (about 72 KB in one block afterwards), so from eink4plus.26 the scan reopens the book and carries on, as long as each pass ends further into the book than the one before. Every refusal is logged with its reason and the free memory (`Refused … at chapter N (…)`), every book left unfinished with `Skipped …`, and a scan that left any ends with their count; the log printed only the first skipped book of a scan before. A scan that logs none of these prepared every book it visited. This is CrossInk's code for every reader, tried on this one: that book finished in the scan after the change, with two reopenings.
- **The scan does not keep a chapter laid out without a picture.** A picture that is not a JPEG needs 72 KB free and a 48 KB block when its chapter is laid out. Without them the chapter was written without that picture and every later one in it, and stayed so until `Delete Book Cache` (read from the log of 2026-12-25 for one chapter of one book: 93,360 bytes free in a block of 48,116). From eink4plus.26 the scan removes such a chapter and reopens the book. If the picture does not fit in a pass that starts with that chapter either, the chapter is left to be laid out when it is read, and the book is tried again at the next scan. **Run once, on 2026-12-25, with eink4plus.26**: the cache of that book was deleted and the book prepared again. At the same chapter the largest block was 49,140 bytes, the picture was left out, and the scan removed the chapter and reopened the book (`Refused … (a picture did not fit in memory)`, `Reopening …`). Fourteen seconds later the chapter was laid out again with no picture left out, and the book finished, 345 chapters. A chapter an earlier build stored this way needs `Delete Book Cache` on its book.
- **Reader menus are black and white.** The chapter list, the reader drawer, bookmarks and the other screens opened from a book are drawn without the gray edge levels the rest of the interface has.

## Keys in a book

On a book page each key does what its page under **Settings > Controls** says. The same pages are in the reader menu's Controls.

| Page | Keys | Starts as |
| --- | --- | --- |
| **Front Buttons** | The bezel's left and right keys, a short press and a long press each, and Orientation Aware | Short press: previous page (left) and next page (right). Long press: nothing. Orientation Aware: off |
| **Select Button** | The key above the volume keys: a short press, a double press and a long press | Short press: Reader Menu. Double press and long press: nothing |
| **Volume Buttons** | The volume keys, listed as Up and Down, a short press and a long press each, and Orientation Aware | As Side Buttons on the other readers, which is what this page is called there |
| **Home Button** | The bezel's home key | As on the X4 Pro |
| **Power Button** | The power key | As on the other readers |

- The bezel's keys and the volume keys reach the firmware as the same two buttons. The touch controller says which of them is held, and that is how each pair gets its own settings.
- A short press or a double press can be any reader shortcut except Quick Actions and Quick Lock. Those two belong to one shortcut each, which the firmware remembers by name, so they are offered for the long presses only. **Controls > Quick Actions** lists the long presses of these three keys among its triggers.
- With another short press on Select, the reader menu still opens from the touchscreen and from the Home key's long press.
- A key that turns pages does so when it goes down if its long press is Ignore, and when it comes up otherwise. Select always acts when it comes up.
- **Select's double press.** Two presses with at most 0.3 seconds between them, the pause the Home key's double tap allows. While a double press is set, a single press waits those 0.3 seconds before it acts, the reader menu included. With the double press on Ignore there is no wait. If the second press is held long enough for the long press, the long press runs and the first press is dropped.
- **Orientation Aware.** The actions belong to four places, Left and Right (the Front Buttons page) and Up and Down (the Volume Buttons page). With the page upright, the bezel's keys are Left and Right and the volume keys Up and Down. A pair with Orientation Aware on takes the place it has once the reader is turned to the reading orientation:

  | Reading orientation | Bezel's keys (Orientation Aware on) | Volume keys (Orientation Aware on) |
  | --- | --- | --- |
  | Portrait | left key Left, right key Right | volume up Up, volume down Down |
  | Landscape, reader turned clockwise | left key Up, right key Down | volume down Left, volume up Right |
  | Landscape, reader turned counter-clockwise | right key Up, left key Down | volume up Left, volume down Right |
  | Inverted | right key Left, left key Right | volume down Up, volume up Down |

  **Dictionary screens.** A definition is paged by any key whose place has a page turn as its short press, so the same keys page the book and the definition in every orientation. Choosing a word (Look Up, clippings) moves the cursor by where the keys sit with the page turned, whatever the two switches say: the keys along the side move it between lines, the keys along the top or bottom between words.

  With both on, the keys along the side of the turned reader do what the Volume Buttons page says and the keys along its top or bottom do what the Front Buttons page says. With one on, two pairs can share a place in landscape and then do the same thing. Before this the volume keys' Orientation Aware exchanged Up and Down in every orientation but portrait; in landscape it now gives them Left and Right.
- In plain text and XTC books Select's long press knows fewer actions than in an EPUB, as the Confirm long press does on the other readers.

## Following CrossPoint's branch

The port was first made from the branch at `d5bdf87d`. On 2026-12-03 it took the branch's changes up to `899f10e7`, and the FreeInk SDK revision that commit pins (`4af0c3c1`):

- the newer display driver: ghosts are cleaned after a frame that drives every pixel, and the black and white clearing cycles at start are gone (the first frame drives every pixel instead). It also keeps the panel's supply on between frames, which this build turns off (see below);
- the frontlight uses the whole brightness range, where the earlier revision stopped at a tenth of it. The SDK's notes say that long use at full brightness still needs checking on hardware;
- a gray screen is copied to the panel faster;
- the larger reading sizes and the frontlight default described above.

On 2026-12-05 the branch had not moved. Two things were taken from elsewhere:

- from the FreeInk SDK's pull request 166, its one commit past the revision above (`de79961`): on a page with pictures the two extra grays are lighter, a third and two thirds of the way from black to the paper, because the levels used for text edges left pictures dark;
- from the vendor's own firmware ([CloudZao/Metalio-E-INK4-Plus](https://github.com/CloudZao/Metalio-E-INK4-Plus), v2.0.86), the shorter wait when the panel supply powers up and the factory's panel voltage, both described below.

On 2026-12-11 the branch was at `be180b69`, eleven commits further, and pins the SDK at `63b438f`. Haptic feedback, which the branch has had from the start, was brought over in this build's own way for eink4plus.20 (see [Haptic feedback](#haptic-feedback)); the motor's driver was already in the SDK revision this build uses. The newer commits were read. Taken, for eink4plus.21:

- **A short black-and-white drive for small changes** (SDK `1415afb`), on black-and-white frames only: see [Small changes in black and white](#small-changes-in-black-and-white).
- **Keys and charger read off the main loop** (SDK `52a2f13`, CrossPoint #4742): see [Keys and charger off the main loop](#keys-and-charger-off-the-main-loop).
- **Two small speed-ups in the renderer** (CrossPoint #4742): rounded corners take a square root only for the pixels on their edge, and an icon drawn at its own size is drawn in runs. CrossPoint measured about 3 ms per keyboard frame for the first. An icon drawn while text bounds are being measured keeps the old path, so nothing changes for the other boards.

Not taken:

- **The short drive on the gray interface, and the black key flash on the keyboard** (SDK `2bbabe1`) that depends on it: the short table would turn this build's flat grays black or white.
- **The sleep image remembered across power-off** (`d5f6d4d7`, SDK `ae4a997`), so that the first frame after wake is driven from what is on the glass. Without a saved frame it makes the first frame two passes over the panel, about twice the 0.7 s it takes now. With one it writes to the SD card at every sleep and collides with CrossInk taking a saved frame for Quick Resume. No ghost after wake has been seen on this build.
- **The panel voltage measured at every start** (`be180b69`, SDK `63b438f`): the same measurement this build tried on 2026-12-05 and dropped, because on this reader it read back the voltage it was set to.
- Gray guards for a touch delay this build does not have, and fewer Home cover reloads, which CrossInk's Library already does its own way.

Not brought over, because CrossInk does these things differently and each needs its own design here:

- **Actions for the side shortcut key.** CrossPoint lets you choose what a tap, a double tap and a long press of BOOT do, anywhere in the interface. That code was not ported. Since 2026-12-05 this build has its own version, made from CrossInk's reader shortcuts: a short, a double and a long press on a book page (see [Keys in a book](#keys-in-a-book)). In menus the key is always Confirm.
- **The delayed touch highlight.** CrossPoint does not highlight a row or key on a quick tap, because drawing the highlight delays what the tap opens. CrossInk highlights on touch-down, so on this board a tap may draw twice.
- **The serial test commands** (`CMD:TAP`, `CMD:KEY`, `CMD:LIGHT`) and the build flag that turns auto-sleep off.

CrossPoint's fix that re-renders a book page with grays when a reader menu closes is not needed: CrossInk never restores a page from a black-and-white copy.

## Panel supply between frames

The SDK revision above keeps the panel's high-voltage supply on for one second after each frame, so that frames in quick succession skip its power-up. This build sets `FREEINK_EPDIY_POWER_HOLD_MS=0` in `platformio.ini`, which switches the supply off straight after every frame. The vendor's firmware does the same, keeping it on only across a page animation.

Powering the supply up used to take about 80 ms per frame, 50 ms of it a fixed wait after waking the supply chip (a TPS65185). The vendor's firmware now waits 4 ms, and so does this build: a frame powers up in about 38 ms. When a frame starts within a few milliseconds of the last one the chip can take longer to answer, so the driver keeps asking for up to the old 50 ms before it treats that as a failure.

The hold was first turned off on 2026-12-03, after a screen drawn with a full refresh slowly faded and showed more and more ghosting on the one reader this build has run on, and seemed cured by it. That conclusion did not hold up. On 2026-12-05 the fade came back once with the supply already switching off after every frame, and then could not be reproduced, not even with the supply held on for 20 seconds after each frame. What triggers it is not known. It happened around using Wi-Fi, but the one Wi-Fi session that was logged drew every frame without error. On 2026-12-09 it was traced to how often the Wi-Fi screens redraw; see [Wi-Fi and the panel](#wi-fi-and-the-panel).

The build option, the shorter wait and the panel voltage code below are commits on top of `4af0c3c1`, in the fork this branch's SDK submodule points at: [glaucon1984/freeink-sdk](https://github.com/glaucon1984/freeink-sdk/tree/xray/metalio-plus-power-hold). Left unset, the SDK holds the supply for a second as before.

## Wi-Fi and the panel

Up to eink4plus.16 the screen darkened during Wi-Fi sessions, grainy and blotchy, until the next redraw; it was worst on the font download's progress screen. USB, the transmit power (8.5 dBm instead of 15) and the panel voltage made no real difference.

**The cause was how often those screens redraw, not the radio.** Outside books every screen is drawn with the calibration table over every pixel, and that table tops up the pixels that do not change: two white frames for a pixel that stays white, one black frame for one that stays black. The font download redrew its progress bar at every progress report, so frames ran back to back, one about every 0.6 s, for as long as the download lasted (254 of them in one logged session). Each pushed all the unchanged white further toward white and all the unchanged black toward black, with nothing the other way: seconds of one-way drive within a few minutes, which leaves charge in the panel. Since eink4plus.18:

- **A fast frame tops up only when the last top-up ended at least 10 seconds ago** (`FREEINK_EPDIY_TUNED_TOPUP_GAP_MS=10000`, read by `EpdiyDriver.cpp` in the SDK). In between it uses a copy of the table without the top-up (`my_waveform_tuned_plain` in the display driver). Clean frames, which are drawn from a cleared screen, top up as before.
- **The font download redraws its progress bar at most every 2 seconds** while a file comes in (`FONT_PROGRESS_REDRAW_MS=2000`, in `FontDownloadActivity.cpp`); the start and the end of each file are drawn at once. In the logs a download went from about 150 frames to 25.

On the test reader, with these two: the progress screen stays clean, "Font installed!" and Home after a download show no darkening and no ghost, the font list left alone for two minutes with Wi-Fi on does not darken, and page turns and a KOReader sync from a book are as before. Other long Wi-Fi sessions, such as file transfer, were not tried on this build.

**What eink4plus.17 did instead is switched off.** It held the line that starts each row of the source drivers (XSTL, on GPIO4) low between frames while Wi-Fi was on, as the vendor's firmware v2.0.86 did, then power-cycled the panel and drew the next screen over every pixel once Wi-Fi was off. That stopped the darkening during a download and left a faint image of the Wi-Fi screens for about 20 seconds after it; held low at other times, XSTL spoiled the page-turn sweep. The vendor removed the step again in v2.0.89 (2026-12-07). The code is still in the SDK, behind `FREEINK_METALIOPLUS_XSTL_LOW_WITH_RADIO`, which this build sets to 0: XSTL is parked high whenever the panel is off, the level it rested at up to eink4plus.16, and the radio's start and stop events that `src/main.cpp` reports to the board (`freeink::metalioplus::setRadioActive`, `MetalioPlusPanelIdle.h`) change nothing. SPV, the gate start line, still follows EPDiy's request and is low while the panel is off; on its own it changed nothing visible.

## Panel voltage (VCOM)

`Settings > Display > Panel Voltage (VCOM)` sets the voltage the panel's common electrode is held at while a frame is drawn. The right value is individual to each panel and printed on its label, inside the reader.

- **Default** is 1200 mV, the vendor firmware's own default, and the value the drive tables were tuned at. Leave it there unless you know your panel's label.
- The fixed choices run from 1000 to 2000 mV in steps of 100, the span of the vendor firmware's "black depth" levels. A change applies from the next frame.
- The vendor's factory stores the label's value in the reader's Bluetooth audio chip, on units whose chip firmware is 1.08 or later, and its firmware uses it from v2.0.80 on. This build asks the chip once, in the background at the first start, and remembers the answer. With a stored value the first choice reads "Panel label" with that value, and the reader uses it. The chip is only read, never written.

What was seen on the test reader, whose chip (firmware V1.00) holds no value: no visible difference in the blacks of a picture between 1200, 1400 and 1600 mV, slightly less ghosting between pages at 1000 mV, and more at 2000 mV. The path with a stored value has not run on any reader.

The supply chip can measure the voltage a panel wants (its kick-back measurement). It was tried here and left out. Read after one second it returns the configured value; left to settle for 40 seconds it reads about 2000 mV from either side, which nothing else on this reader supports.

## Gray covers and fills

Outside books the interface is drawn as a 16-level image. CrossPoint's branch uses two of those levels by default, on the edges of text, icons and corners, and leaves fills and cover thumbnails as black and white dot patterns. Its full mode is a build option, `CROSSPOINT_GRAY_UI_FULL_TONE`, which the branch leaves off because the screen changes looked bad to its authors: on this panel a smooth gray is a push to black and a pull back, so a gray area passes through black as it appears.

Since 2026-12-05 this build sets `CROSSPOINT_GRAY_UI_FULL_TONE=1` in `platformio.ini`. On the one reader it runs on, the gray covers were preferred to the dotted ones.

- Cover thumbnails on Home and in the Library are drawn in grays, from an 8-bit copy stored in the thumbnail file after its 1-bit pixels.
- The two dither colors, used for selection highlights and progress bars, are flat grays.
- A thumbnail made by an earlier build has no gray copy and is made again the first time it is shown, so the first visit to Home and to each Library page is slower. A cover that cannot give a gray copy, such as a GIF, gets a `.nogray` file beside its thumbnail and keeps its dots.
- The cost is the one the branch names: gray areas pass through black when a screen is entered or a grid is paged.
- Without the flag the build is as before. Thumbnails that carry a gray copy still work there.

The Library's own check of a grid thumbnail did not ask for the gray copy, so its covers stayed dotted with the full mode on; it does now.

## The Library's cover grid

Three things in the Library's grid of covers (Recently Read shown as a grid) are particular to this board. All three date from 2026-12-05.

- **The volume keys move by a row, the bezel's keys by a cover.** Both pairs reach the firmware as Up and Down, and everywhere else in the menus both move the selection one step. In the grid the volume keys go up and down a row and the bezel's left and right keys go to the cover before or after. Up from the first row goes to the header's controls, and down from the last row wraps to them. Holding a key of either pair still jumps a page, and the list view still moves one row with either pair.
- **The drawn covers are kept between frames.** A selection move used to redraw the page from the card: nine thumbnail files, each with its gray copy. On the test reader that drawing took about 1.2 s for a full page; put back from memory it takes about 0.06 s. What is left of a selection move is the panel's own time for a gray frame, about 0.6 s. A kept cover is dropped when another book takes its place, when its thumbnail is made again, and after a book action. This costs up to about 0.9 MB of PSRAM while the Library is open.
- **The first frame and every change of page are drawn clean**, every pixel driven, where the Library used to update only the pixels that changed. That left traces of the screen before and of the covers of the page before. Selection moves stay changed-pixels updates.

Home is drawn clean every time it opens as well, from the same date. CrossPoint's branch does that only when Home opens from a book; with gray covers and fills on the other screens, their traces showed on Home too.

## Page turn animation

`Settings > Display > Page Turn Animation` (on by default) makes a page turn in an EPUB sweep across the screen: right to left for the next page, left to right for the previous one, in every orientation. The idea and the driver's wipe mode come from the vendor's firmware, where a wipe is the default page effect.

- The page is drawn as ten bands, each starting one waveform phase (16 ms) after the one before, so the sweep takes about 144 ms. Every pixel is driven exactly as on a plain page turn, only later along the sweep.
- A swept turn takes about 185 ms longer than a plain one: the nine extra phases, and about 40 ms to pack the page. Its frame takes about 750 ms on the test reader (about 810 ms before the changes under "Faster page turns" below), and about 620 ms when the driver has prepared it ahead, because the comparison with the old page and the packing are then already done.
- Drawn plain, as before: a turn that gets the periodic full refresh, a page with pictures and the page right after one, and a turn with more turns already queued behind it, so a burst of key presses is as quick as without the animation.
- Other book formats and the rest of the interface are not animated.

The vendor's wipe did not run as it came: its per-pixel lookup is too slow for this panel's line feed in this build, and every swept frame failed in its first phase. A plain page turn already uses about 38 µs of the roughly 40 µs each of the two line producers has per row, most of it reading the page from PSRAM. The driver here packs the page to a 4-bit code per pixel for a swept frame (a text page has at most 16 different old and new level pairs) and uses a 256-byte table per phase, which brings a swept row to about 28 µs. That costs 416 KB of PSRAM from the first swept turn on. If a swept frame's line feed fails anyway, the frame is redrawn plain, and after three such frames the animation stays off until the reader restarts.

The serial log shows it: each frame line carries `wipe=` (0 plain, 1 swept, 2 a swept frame that failed and was redrawn, 3 a frame the driver would not sweep), `phase=` (phase period in microseconds) and `row=` (what a row cost the slower line producer).

The code is one commit in the SDK fork above and one in a fork of its display driver, [glaucon1984/epdiy](https://github.com/glaucon1984/epdiy/tree/xray/metalio-plus-wipe), which the SDK fork's submodule points at; that fork's `FREEINK.md` has the details. Seen on the test reader in portrait and landscape; the upside-down orientations use the same two code paths with the direction reversed and were not looked at separately.

## Faster page turns

Since 2026-12-05 a page turn in an EPUB starts to show much sooner. On the test reader, with anti-aliased text and the animation on, the time from the reader deciding to turn until the page visibly starts to change went from about 530 ms to about 210 ms for a forward turn made after a pause on the page, and to about 370 ms for any other turn. Since 2026-12-06 the forward turn after a pause takes about 50 ms (see [The driver's frame, prepared ahead](#the-drivers-frame-prepared-ahead) below). The finished page is the same as before: no pixel is driven differently.

Four changes made the first step, in the order they act during a turn:

- **The volume keys wake an idle reader at once.** After a second without input the main loop waits up to 50 ms between looks at the keys. The touch panel, the bezel's keys and the power key ended that wait early; the volume keys did not. They do now, from the read of the key chip the wait already made for the power key.
- **The next page is drawn while this one is read.** About a tenth of a second after a page is shown, the reader draws the text of the following page into three spare buffers: the black-and-white frame and the two anti-aliasing planes, 312 KB of PSRAM in all, which takes about 210 ms. A forward turn then has nothing to draw. The status bar and clipping marks are added at the turn, so they are current. A key or a touch stops the drawing at its next line of text.
- **The panel's supply comes up while the page is prepared**, not after it, so the frame no longer waits about 38 ms for it.
- **Black and white pixels change from the frame's first phase.** The page-turn waveform table ended every transition together, so text waited about eleven phases (175 ms) for the few pixels with the longest transition, a gray edge where the old page had ink, and nothing visible happened meanwhile. The table used for text pages now starts every transition together. Each pixel gets the sequence it got before, only earlier; gray edges finish a little after the letters. With the animation, the new page now visibly replaces the old one across the sweep. Pages with pictures keep the old table, whose grays arrive together.

Only the render that a turn inside a chapter asks for may use a page drawn ahead, and only if it is still that page with the same layout, font and margins. Any other render (a setting, a bookmark, a menu closing, a relayout) discards it and it is drawn again afterwards. Drawn at the turn as before: a backward turn other than the one to the page just left (see "The page just left, kept" below), the first page of a chapter, a page with pictures, the periodic full refresh, turns queued in a burst, and a turn made before the drawing ahead has finished. It is used with anti-aliased text in black on white, not in Night Mode.

A volume key turns the page when it is released, because it has a long press to tell from a short one. With its `Long Press Action` set to Ignore under `Settings > Controls > Volume Buttons` it turns when pressed, as the bezel's keys do.

Two build flags add timing to the serial log, for test builds: `-DCROSSINK_PAGE_TURN_TIMING=1` writes a `Turn ms:` line per page (from the turn being decided through each drawing pass, whether the page had been drawn ahead, and whether it was a turn back), a `Prepare ms:` line per page drawn ahead and a `Frame ahead ms:` line when the driver has prepared its frame for it; `-DFREEINK_EPDIY_FRAME_PARTS_LOG=1` makes the display driver write where each frame's time went, and whether the frame had been prepared ahead. Set them in the `PLATFORMIO_BUILD_FLAGS` environment variable. The numbers in this section are medians from such builds: 19 to 60 turns per figure, one reader, one book.

The waveform table and the driver's timing calls are one more commit in the display driver fork, and the early power-up one more in the SDK fork (see "Page turn animation" above for both).

### The driver's frame, prepared ahead

With the page drawn ahead, a forward turn still waited about 210 ms, and about 145 ms of that was the display driver's own preparation: expanding the page to the panel's format, adding the grays, comparing it with the page on the glass, and packing it for the animation. Since 2026-12-06 that is done ahead as well.

- **While the page is read.** Once the next page is drawn into its three buffers, the reader hands them to the display driver, which works out its own frame from them: the page in the panel's format, its difference from the page on the glass, and the packed page for the animation. That takes about 180 ms, after the 210 ms of drawing, so a turn is fully prepared about half a second after a page appears. The same key or touch that stops the drawing stops this too.
- **At the turn.** The status bar and clipping marks are still drawn at the turn, so the frame the driver is given differs from the one it prepared in those pixels. The driver keeps the black-and-white frame it prepared from, compares the two, and redoes only the groups of eight pixels that differ, about 900 of them for a status bar, in about 6 ms. Nothing is drawn ahead for the status bar, so page number, progress and clock are current, and anything else drawn at the turn (a clipping mark, a toast) is handled the same way.
- **The panel's supply starts when the turn is decided.** With nothing left to draw, its 38 ms power-up had nothing to run beside. It now starts in the page turn itself, before the page reaches the driver, and is up about 11 ms before the frame needs it.

On the test reader, from the turn being decided to the frame's first phase: 51 ms (50 to 55 over 19 turns), where it was 207 ms. The page is complete after about 670 ms, where it took about 830 ms. Each of those frames ran the same 38 phases as a frame worked out at the turn. What is left of the 51 ms is the reader's own work: loading the page from the card (22 ms), checking its fonts (9 ms), copying the frame and drawing the status bar (9 ms), and the driver's comparison (6 ms).

The driver's frame is used only for the page it was prepared from and only if no other frame was drawn since; otherwise the turn goes the way described above, about 210 ms. A turn made in the half second before the preparation is finished does that too (two such turns took about 190 ms). It costs about 1.8 MB of the reader's 16 MB of PSRAM while a book is open; about 8 MB stays free.

That the patched frame is the frame the driver would have worked out at the turn was compared on a PC, byte for byte: the page in the panel's format, the difference image, the set of level pairs (which decides how many phases a frame runs) and the packed page.

The code is one more commit each in the display driver fork (`FREEINK.md` there describes it) and in the SDK fork (`prepareNextFrame()`, `displayPreparedFrame()` and `expectFrame()` on the panel driver).

### The page just left, kept

A backward turn had nothing prepared and took about 360 ms to start. Since 2026-12-09 a turn back to the page just left finds its page already drawn.

- **Three sets of buffers where there was one.** A page drawn ahead used to be drawn over as soon as it was on the screen. Now the buffers of the page being read and of the page before it are kept, and the next page is drawn into a third set. A turn looks its page up in the three.
- **Nothing is drawn for it.** Only the next page is ever drawn ahead, as before, so the work per page read is the same. That is also its limit: the kept pages are the ones that were drawn ahead, so a second turn back in a row, or a turn back from a page that was itself drawn at the turn, is drawn at the turn.
- **The driver's frame is not prepared for it.** The driver holds one prepared frame, for the next page. A turn back goes through the driver's own preparation, about 140 ms, which is most of what is left.
- **Forward again is covered.** After a turn back, the page come from is still held: only the driver's frame for it is worked out again, in about 180 ms, and the turn forward then starts as any prepared turn does.

On the test reader, from the turn being decided to the frame's first phase: 197 ms (189 to 207 over 12 turns back to the page just left), against 363 ms (282 to 388 over 21) for turns back drawn at the turn in the same session. The page is complete after about 820 ms, where it took about 985 ms. Forward turns in that session started after 59 ms (54 to 75 over 26); loading the page from the card took 28 ms there against 22 ms in the session above, for turns drawn at the turn as well, and why was not traced.

It costs two more sets of buffers, about 0.6 MB of PSRAM, taken over the first two turns in a book. With a book open 6.1 MB of the 16 MB was free in that session. Without room for a new set the reader draws the next page over the page before, then over the page being read, which is what it did before.

The same rule decides what may be used: any render that is not a turn inside the chapter discards all three sets. The code is in CrossInk only (`PreparedPages` in `src/activities/reader/PreparedPage.h`); the SDK and the display driver are unchanged.

## Small changes in black and white

The screens opened from a book are black and white: the reader menu, the chapter list, bookmarks, footnotes, the percent picker and the selection of text to clip. Moving the cursor in one of them changes a sliver of the screen, and until eink4plus.20 that sliver was drawn with a pass over the whole panel, the same one a page turn gets.

A fast black-and-white frame that changes at most a quarter of the panel's 8-pixel groups is now driven on the changed pixels alone, with the display driver's short table: 7 phases toward black or 8 toward white, where the trimmed table has 29. This is the FreeInk SDK's "DU path for small changes" (`1415afb`), which CrossPoint's branch gained after this port last followed it, and the table was already in this build's display driver. The serial log names such a frame `DU frame` with `waveform=short`.

- **Measured** on the one reader with a test build (2026-12-11): 10 such frames took 223 to 253 ms. The ordinary fast frames without a sweep in the same session took 513 to 579 ms (4 frames).
- **Where it does not apply.**
  - A frame that asked for the page-turn sweep keeps it, so a page turn looks as before. With Page Turn Animation off, a turn between two pages that differ little (the end of a chapter) can take the short drive.
  - A larger change keeps the whole-panel pass: CrossPoint found that this drive leaves ghosts there.
  - **The gray interface outside books never takes it** (Home, the Library, Settings, the word selection of Look Up, definitions and X-Ray cards). The short table knows black and white only and would turn a gray into the nearer of the two. CrossPoint accepts that for its gray edges; this build's selection highlights, progress bars and covers are flat grays. A cursor move there still takes about 530 ms.
- **In the code.** `FREEINK_EPDIY_SMALL_CHANGE_DIVISOR=4` in the board's environment in `platformio.ini`; without it the SDK behaves as before. `EpdiyDriver::display()` chooses the drive and `drawFront()` runs it as EPDiy's `MODE_DU` over the difference from the last frame. A frame drawn this way counts as a built-in table's frame, so the gray screen that follows starts with its clear cycle, as after any book page.
- **Checked** by eye on that reader: moving through the reader menu with the volume keys felt quick, and words highlighted after a hold looked right. All ten frames of the log followed a hold on a word; which screen drew them was not noted, and the word selection of Look Up is not one of them (it is gray). Not tried: the chapter list, bookmarks and footnotes with keys, a page turn with the animation off, and looking closely for traces where the cursor was.

## Keys and charger off the main loop

The volume keys and the power key are inputs of the I/O expander, and whether USB power is present is asked of the charger; both are I2C reads on the bus the panel's supply chip and the touch controller share. This build read them from the main loop. CrossPoint measured single reads of the expander stalling for 70 to 220 ms on this board and swallowing fast taps, and moved both reads off the loop (SDK `52a2f13`, CrossPoint #4742). From eink4plus.21 this build does the same:

- The SDK's touch sampler task reads the keys every 20 ms into a copy the main loop reads (`InputManager::plusExpanderKeys()`). CrossPoint reads every 50 ms; 20 ms is how fresh a direct read was here, and a key that turns the page as it goes down should not start later than before.
- A small task (`usb_poll` in `lib/hal/HalGPIO.cpp`) asks the charger every 500 ms; `isUsbConnected()` reads its answer. It is stopped before the reader powers down.
- **Measured:** a test build logged every key read the bus held for 20 ms or longer (`FREEINK_METALIOPLUS_KEY_POLL_TIMING=1`). In about four minutes, one of them of page turns and menus, there was none. So the stalls did not show on this reader in that session, and no gain is claimed; the reads are simply no longer the main loop's.
- **Checked** on that reader: page turns with the volume and front keys, and the battery icon following the cable in and out.
- **A failed read is not a pulled cable**, from eink4plus.26. When the charger did not answer, the firmware asked whether the battery was charging instead. That is false for a full battery, so one failed read with the cable in counted as the cable out, and Prepare Books While Charging gives up its scan when the cable goes. The task now keeps its last answer through six failed reads in a row (3 s) before it takes that stand-in, and the scan is given up only when the cable has been out for 1.5 s (`UNPLUG_CONFIRM_MS` in `ChargingBookPreparation::wait()`). The log says what cancelled a scan: `Scan cancelled: power key` or `cable out`. No scan is known to have ended this way. One ended early in the night of 2026-12-24 with nothing in a log, and this is the one path found that could do it. On the reader, on 2026-12-25: the power key cancelled a scan with its log line; with the cable pulled the reader gave up the scan and switched off, and the log line for it could not be read without the cable.
- **The I2C read errors in the log** come about once in 50 s during a scan and far more often during a download over Wi-Fi. In the logs of 2026-12-24 and 25 all 872 are failed reads, none a failed write, and they fall on a grid of 125 ms during downloads and about 500 ms otherwise. That fits the touch controller not answering one of the idle reads the touch task makes 100 times a second; the task ignores a failed sample. The log line carries no address, so this is the likely source and not a proven one. Nothing was changed for it.

## Hyphenation and language downloads

`Settings > Reader > Page Layout > Hyphenation Packs` and `Settings > System > Device > Download Languages` said "Downloads unavailable" up to eink4plus.15. CrossInk gives its official builds the address of its own storage at build time and leaves it empty in any other build. From eink4plus.16 on this board's environment sets `ASSET_DOWNLOAD_BASE_URL` in `platformio.ini` to the [`assets`](https://github.com/glaucon1984/crossink-xray/tree/assets) branch of this repository, read through `raw.githubusercontent.com`.

- **What is there.** The tree a reader asks for: `catalogs/stable/hyphenation.json` (German, Spanish, French, Italian, Polish, Portuguese, Russian, Swedish, Ukrainian), `catalogs/stable/hyphenation/fi.json` (Finnish), one language catalog per set of interface texts, and under `snapshots/<revision>/` the packs with their license notices and sources. The reader checks every file against the size and SHA-256 its catalog or index gives.
- **The hyphenation packs are CrossInk's**, byte for byte: generated here from the same sources, they come out as the snapshot CrossInk publishes (`419aa31b`).
- **The language packs are this fork's own.** A reader accepts only language packs made from the English texts it was built with, and looks for their catalog under the checksums of those texts, so CrossInk's packs cannot serve a build that has texts of its own. The texts added by this fork were translated by an AI model, not by speakers of the languages.
- **How it is made.** `scripts/export_device_assets.py --output <folder of the assets branch> --version <firmware version> --source-commit <full commit>` runs CrossInk's own builders (`publish_language_assets.py`) and writes plain files, where CrossInk's script uploads to its storage. Run it on Linux or in WSL: the builders use POSIX paths and fail under a Windows Python. It adds and never removes; a snapshot that exists is never rewritten.
- **When to run it again.** For every release in which an interface text was added or changed in `lib/I18n/translations/`. The language catalog's place then changes with the texts, and without a new export `Download Languages` finds nothing for the new firmware (hyphenation is not affected). Commit the result on the `assets` branch with a `.gitattributes` of `* -text`, so that Git stores every file byte for byte, and push it before the release.
- A catalog may be at most 8192 bytes; the language catalog is 4597 bytes with 34 languages.
- **Checked.** On a PC, the firmware's own catalog parser accepts the three catalogs, and fetched from GitHub all 44 packs and the 285 license and source references of their indexes match their sizes and SHA-256. On the one reader, on 2026-12-06, with a test build written over USB: the Italian and French hyphenation packs were downloaded, installed and removed again, and the Spanish interface language was downloaded and put to use. The serial log of that session has no error from the downloads.

## Font downloads

`Settings > Reader > Font Options > Download Fonts` offers CrossInk's `.cpfont` packs on the other readers: one bitmap file per size, 8 to 20 pt, which reads small on this panel. From eink4plus.17 on this board's environment sets `FONT_MANIFEST_URL` in `platformio.ini` to a catalog of TrueType and OpenType faces on the same [`assets`](https://github.com/glaucon1984/crossink-xray/tree/assets) branch, under `fonts/ttf/`. The reader draws them at every size it offers, 8 to 33 pt.

- **What is there.** The 24 families CrossInk offers (`lib/EpdFont/scripts/sd-fonts.yaml`), each as its regular, bold, italic and bold italic faces, 95 faces in all: Lexend Deca has no bold italic, which CrossInk's packs draw with the upright bold. Since 2026-12-13 also 36 families by Nico Verbruggen (`scripts/ttf-font-collections.yaml`), 142 faces: [Amaron](https://github.com/nicoverbruggen/amaron) and Amaron Text, and 34 families of his [ebook-fonts](https://github.com/nicoverbruggen/ebook-fonts) collection, which are fonts adjusted for e-readers. `fonts.json` is the catalog; its `baseUrl` names a snapshot folder with the faces, their `SHA256SUMS` and, in `licenses/<family>/`, each family's license and the source of every face. A reader finds new families the next time it opens Download Fonts; no new firmware is needed for them.
- **Licenses.** CrossInk's 24 are under the SIL Open Font License; Domitian may also be used under the AGPL with a font exception or the LPPL. Static faces are copied unchanged. The faces CrossInk takes from a variable font (Bitter, Vollkorn, Alegreya, Inter, Lexend Deca) are static instances at the weights CrossInk's packs use, Bitter's regular at 500; none of these families reserves the name it is published under. Nico Verbruggen's families are his files, copied unchanged under the names he gave them. They are under the OFL, except Cartisse, which is under the Bitstream Charter license. Eleven families of ebook-fonts are left out: nine are published under a name, or a word of one, that the font they were made from reserves, which the OFL does not allow a modified version (NV Charis and its two variants, NV Gentium, NV Erewhon, NV Cardo, NV Bitter, NV Ancizar Sans and Serif), and two are not under the OFL as published (NV Adelph, NV Legible Next). The list file gives the reason for each and says what to check before adding a family.
- **On the reader.** A family installed as `.cpfont` packs under the same name shows as an update, and installing it replaces the packs with the faces. `Download Font Size Range` is left out of this build's settings (`FONT_MANIFEST_SCALABLE_ONLY`), since every face serves every size. Every face is checked against the size and CRC-32 in the catalog, and as a font the reader can open, before it is put in place.
- **Italic by file name.** Libre Baskerville's and OpenDyslexic's italic files are flagged as upright inside. The reader now also takes a face for italic when its file name says "Italic" or "Oblique", for every TTF/OTF font on the card, not only downloaded ones. The font index on the card is rebuilt once for this (`fontcatalog::Version` 3).
- **How it is made.** `scripts/build_ttf_font_catalog.py --output <assets branch>/fonts/ttf --base-url https://raw.githubusercontent.com/glaucon1984/crossink-xray/assets/fonts/ttf/` fetches the sources `sd-fonts.yaml` and `ttf-font-collections.yaml` name, makes the static instances with fontTools, checks the reader's limits (2 MiB a face, 6 MiB a family, no variable font, no two faces of the same style) and writes a new snapshot and the catalog. It needs `fonttools` and `pyyaml`, and runs under a Windows Python as well. A snapshot that exists is never rewritten, and the catalog has one folder for all faces, so a new snapshot holds every family again: a family the catalog already offers is copied from the snapshot it is in, byte for byte, so that readers that have it see no update (`--refresh <family>` makes it again from its sources).
- **Checked.** Fetched from GitHub as the reader fetches them, the catalog and all 95 faces match their sizes and CRC-32; on 2026-12-13 the same for the 237 faces of the 60 families, of which the first 95 are byte for byte those of the first snapshot. The catalog grew from 23 to 37 KB. It no longer repeats each face's SHA-256, which the reader does not read, so that the reader holds about as many strings while it parses it as before. The 60-family list was not opened on a reader before it was published. It was opened on one the same day, after publishing: the whole list showed, and Amaron downloaded, installed and read well. The other 35 new families were not each installed on a reader.

## Selecting a word by touch

Holding a finger on a word selects it for Look Up (the dictionary or an X-Ray card) or Clip. CrossInk waits a fixed second before it reacts. Here the wait is a setting, `Settings > Controls > Taps & Gestures > Long-press Time` (0.3, 0.5, 0.7 or 1.0 s), and it starts at 0.3 s on this board. The same time applies to holding a word inside a definition or a card. A tap that rests on the page longer than this selects a word and turns no page; on the test reader, deliberately slow page-turn taps did not do that at 0.3 s.

When the hold completes the reader tells the display driver that a frame follows (`expectFrame()`, as a page turn does), so the panel's supply comes up while the page is read back from the card and its words are measured.

Measured on the one reader with a test build (11 holds, one book, 139 words on the page), from the hold completing to the highlight being complete: 804 ms. Reading this page and the next from the card 41 ms, the book's settings file 3 ms, measuring the words 71 ms, the frame 644 ms. The supply had been up about 120 ms when the frame needed it, so the frame did not wait for it. With a 0.3 s hold that is about 1.1 s from the finger touching the glass; with CrossInk's second, and the supply's 37 ms on top, it was about 1.85 s (worked out from these parts, not measured).

**Open:** the highlight's frame is the long part. This screen is part of the gray interface, so the short drive of eink4plus.21 does not apply to it (see [Small changes in black and white](#small-changes-in-black-and-white)). The driver draws it as a clear cycle followed by every pixel from white, of which the 15 phases that draw are 239 ms and comparing the frames 73 ms. A frame of the changed pixels alone would be shorter, and since a finger lifting is only acted on once that frame has ended, the definition would follow sooner too.

## Haptic feedback

The reader has a vibration motor, and CrossPoint's branch uses it. `Settings > Controls > Haptic Feedback` has three choices:

- **Off**, the starting value.
- **Screen Only**: a short pulse when the reader takes a touch on the screen.
- **Screen + Front Keys**: the same, and a pulse when one of the bezel's three touch keys goes down: previous page, home, next page. They do not click, so the pulse is their click. The home key gives two pulses when it is held long enough for its long press, and none on a book page where `Home Button > In Reader` has it disabled.

The volume keys, Select and Power click by themselves and never vibrate.

CrossPoint's three choices are Off, On Touch, and On Touch + Page Turn, which adds its two page keys. This build's third choice adds the home key as well, and the names say what vibrates.

`Haptic Intensity` (Low, Medium, High; High to start with) sets both how hard the motor is driven and how long a pulse lasts: 35, 50 and 70 ms, the vendor firmware's three levels.

On the screen, a touch the reader does nothing with stays silent: a tap on an empty part of a menu, or a tap for the page before the first one. One touch gives one pulse. A finger that rests until the reader recognises a hold, such as a word selected in a book, gives two short pulses, also when the touch had already given its single pulse.

**How it differs from CrossPoint.** CrossPoint calls its haptics from each place in its code that accepts a touch. CrossInk has about eighty such places and no shared one, so this build watches for the reaction instead (`src/HapticFeedback.cpp`). `MappedInputManager::update()` reports what each input frame holds, and `ActivityManager` reports every redraw and every change of screen an activity asks for. A reaction in a frame that carries a touch is that touch being taken. A page turn that has to wait for the page still being drawn asks for no redraw yet, so the reader's turn queue reports it too. A reaction while a key is down belongs to the key and gives no pulse. The bezel's touch keys are simpler: `MappedInputManager::update()` sees each of them go down and the pulse follows at once, whatever the key then does. The motor itself is the SDK's `HapticManager`, which CrossPoint uses as well: it plays from a timer, so no pulse holds up input or drawing, and it is switched off before the reader powers down.

**What follows from watching reactions.** A screen that redraws by itself (a download's progress, the clock) while a finger is down can give that touch a pulse it did not earn. A touch that changes nothing on the screen and opens nothing gives none.

**Checked on the one reader**, on 2026-12-11, with two test builds written over USB: the pulses on the screen with the first, and Screen + Front Keys with the second, which is the code of eink4plus.20. **Not gone through one by one:** each case below, and how the three intensities compare. To check: choose Screen Only, tap a menu row (one pulse as the row highlights), tap an empty area (none), turn pages by tap and by swipe (one pulse each, also when turning faster than the screen follows), hold a word in a book (two pulses), press a bezel key (none); then choose Screen + Front Keys, press each bezel key (one pulse as it goes down), hold the home key (two pulses), and press a volume key (none).

## Known gaps

- Used on one reader only, and not all of it (see "Where it comes from").
- No BLE page turner: CrossInk has none. Haptic feedback is there since eink4plus.20 (see [Haptic feedback](#haptic-feedback)).
- Two-finger gestures need one finger above the other. On the reader this was tried on, the touch controller reported two fingers held side by side, at the same height, as a single touch midway between them, even 3 cm apart. A two-finger swipe up or down with the fingers side by side is therefore taken for a one-finger swipe. The one-finger slides under **Settings > Controls > Taps & Gestures > Edge Gestures** can carry the same actions. The **Two-finger Swipe** page says so under its title on this board.
- Light sleep is not used; the SDK notes say it corrupts the frame buffers on this chip for now.
- Going from a book straight to the File Browser uses a fast refresh, which can leave a faint trace of the page. Home and the Library open with a clean frame since 2026-12-05.
- Icons CrossPoint has no large artwork for are enlarged from the small ones and look softer than their neighbours.
- A custom boot image should be 684×1216 or smaller.
- The Home screen re-reads the cover on every redraw, and unlocking Quick Lock repaints the whole screen: the snapshots those two use are larger than CrossInk allows for here. Slower, not wrong.
- The serial tool for tuning gray levels (`scripts/gray16_tune.py`, `docs/gray16-tuning.md`) is included but not connected to the serial command parser.

## Building

The ESP32-S31 needs a newer toolchain than the other boards: pioarduino platform 61.04.00-RC1 and PlatformIO Core 6.2 or later. The display driver is a nested submodule, so fetch submodules recursively.

```sh
git submodule update --init --recursive
pio run -e metalio_eink4_plus
```

The build writes `firmware.factory.bin` (bootloader, partition table and firmware, for flash offset 0x0) and `firmware.bin` (firmware alone, for offset 0x10000) to `.pio/build/metalio_eink4_plus/`.

## Flashing

- **The first flash must include the bootloader.** The bootloader has to suit the firmware: with one from another ESP-IDF the panel did not come up, or drew very slowly. (CrossPoint Reader's web installer has had a bootloader from ESP-IDF 6.1.1 since 2026-12-18, and with this firmware, built with ESP-IDF 6.1, it works; see below.) `pio run -e metalio_eink4_plus -t upload` writes everything, and so does writing `firmware.factory.bin` at offset 0x0.
- **Builds on CrossInk 2.1.0 have a partition table of their own, and a reader that runs eink4plus.22 or older has to be written once more over USB.** CrossInk 2.1.0 with this port is about 33 KB larger than the 6.4 MB firmware slot the other boards have. `partitions_metalio_eink4_plus.csv` is the table CrossPoint Reader's build for this board uses: two firmware slots of 7.7 MB (`app0` at 0x10000, `app1` at 0x7C0000) and 512 KB of `spiffs`, where there were 3.4 MB.
  - **Moving to it.** An update over Wi-Fi or from the SD card writes a firmware slot and never the table. A reader with the old table refuses the larger firmware before it writes anything (its log says `Firmware too large`, the screen that the update failed) and stays as it is. The table has to be written once over USB; updates work as before after that. There are three ways:
    - **CrossPoint Reader's web installer, with the firmware alone** (`…-firmware.bin`) given as `Custom .bin`; the steps are under "A first install without esptool" below. It writes its own bootloader, this same table (since 2026-12-18; its source, `crosspoint-tools`, `METALIO_PLUS_PARTITION_TABLE`), the boot selector and the firmware, and leaves the settings region alone. **Tried on 2026-12-24 on the one reader**, put back to eink4plus.22 with the old table first: afterwards a read-back showed the installer's bootloader and this table, the settings region byte for byte what it was before, and the new firmware started. The installer's bootloader is built with ESP-IDF 6.1.1 and this firmware with ESP-IDF 6.1 (pioarduino 61.04.00-RC1, which CrossPoint's branch went back to because screen updates failed on 6.1.1). A bootloader and a firmware from different ESP-IDF builds left the panel dark or slow before; with this pair the first two screens took 0.70 s each, as they do with this build's own bootloader. Sleep and wake, page turns in a book, downloads over Wi-Fi and the update over Wi-Fi to eink4plus.23 were tried with that bootloader the same day and work.
    - **The full image**, `…-esptool-full.bin`, at offset 0x0 with esptool. It carries this build's own bootloader. Like every write of the full image it blanks what the reader keeps in itself (see "The full image is for the first install" below).
    - **From the source**, `pio run -e metalio_eink4_plus -t upload` writes the bootloader, the table, the boot selector and the firmware and leaves the settings region alone.
  - **What it changes on the reader.** CrossInk keeps downloaded interface languages and hyphenation packs in `spiffs`. When a reader with PSRAM has less than 3.4 MB there, CrossInk keeps them in `/.crosspoint/asset-cache.bin` on the SD card, a file of 3.4 MB that it makes at the first download, and loads what is in use into PSRAM at start. It is what CrossInk does on a Picco with its factory table. The room for packs is what it was. The two language slots are in the same place of the flash under both tables, so an installed language is still found; hyphenation packs are downloaded again.
  - **Going back.** The full image of eink4plus.22 at offset 0x0 puts the old table back.
  - Run on the one reader on 2026-12-24: first from the source over USB, then, from eink4plus.22 with the old table again, with the web installer. On that reader the pack file on the SD card was already there the second time, so a first download after the web installer was not seen.
- Later updates use the firmware alone, through the SD card firmware update: copy the file to the card and choose it under `Settings > System > SD Card Firmware Update`.
- **Updates over Wi-Fi, from eink4plus.15 on.** `Settings > System > Check for Updates` asks GitHub for this repository's release marked "Latest" (`CROSSINK_OTA_RELEASE_URL` in the board's environment in `platformio.ini`), where the other readers ask for CrossInk's. It offers the release when its build counters are higher than the running firmware's: the tag `2.0.0-xray.1-eink4plus.15` is newer than a firmware that reports `2.0.0-xray.1-eink4plus.14-metalio_eink4_plus`. CrossInk's own comparison reads only the `2.0.0`, so it saw every build of this fork as the same version. The file it takes is the one whose name ends in `-metalio_eink4_plus-firmware.bin`; the esptool image is not a file the updater can write. It is downloaded to the SD card, checked against the SHA-256 that GitHub lists for it and against this board's tag, and only then written, into the firmware slot that is not running, as an update from the SD card is. Pre-releases are not offered, since GitHub's "Latest" is never one. A release therefore needs nothing new: a tag of that form and the firmware-alone file under its usual name. The rules are in `src/network/OtaForkRelease.h`, with host tests in `test/ota_fork_release`. Builds up to eink4plus.14 ask CrossInk's releases and are offered nothing, so the first update that brings this in comes from the SD card. **Run once, on the one reader, on 2026-12-06**: a test build of this code that reports build 0, written over USB, was offered `2.0.0-xray.1-eink4plus.15`, downloaded its firmware file and checked its SHA-256 in about 50 seconds, wrote it to `app1` in about 45 seconds and restarted into it. Like the SD card update it leaves the reader running from the other slot (see below for what that means for a later write over USB). The serial log of that update has 114 of the I2C read errors that otherwise show up about once per capture; nothing visible came of them. **With the 7.7 MB layout, run once on 2026-12-24**: a test build that reports eink4plus.22, installed with the web installer, was offered `2.1.0-xray.1-eink4plus.23`, wrote it to `app1` at 0x7C0000 and started from it. It took about three minutes; the log shows two frames of the progress screen that failed while the flash was written and were drawn again. **Those were one frame**, the progress screen at 100%, tried four times in each of the updates to eink4plus.23, .24 and .25 and never shown (the panel got 680 of its 688 rows each time). It is drawn when the write has ended, while the firmware reads the slot back to check it, and a flash read holds off the interrupt that feeds rows to the panel. The write itself did not disturb frames, because its reads of the SD card take the bus lock a frame takes. From eink4plus.26 the read-back takes that lock for each 64 KB block, so a frame is sent between blocks. The update from the SD card uses the same code. **Run once, on 2026-12-25**: a test build with this change, which reports eink4plus.25, was offered `2.1.0-xray.1-eink4plus.26` and wrote it to `app0`. The download and its check took 146 s, the write 75 s and the read-back 3 s. A frame of the progress screen was drawn during the read-back and completed, and the log has no stream fault.
- **The full image is for the first install, not for every update.** It is one block from offset 0, and the part of it between the partition table and the boot selector (0x9000 to 0xe000) is blank. Writing it therefore erases what the firmware keeps in the reader itself and not on the SD card: the screen calibration, and the secret that the stored keys of protected books are wrapped with, so those books have to be unlocked again. This follows from the image's contents; it was not tried on a reader that held such data.
- **The release files are named by use** from eink4plus.14 on: `…-firmware.bin` is `firmware.bin`, the firmware alone, for a web installer and for the SD card update, and `…-esptool-full.bin` is `firmware.factory.bin`, the full image for esptool at offset 0. Earlier releases call them `…-app.bin` and `…-full.bin`.
- **A first install without esptool.** CrossPoint Reader's web installer, [crosspointreader.com/install](https://crosspointreader.com/install), takes a firmware file of your own: choose Metalio, then Metalio E-INK4 Plus, then `Advanced options > Custom .bin`, and give it the firmware alone. It needs Chrome or Edge. For this reader it writes its own bootloader at 0x2000, a partition table, the boot selector and the file at 0x10000, and leaves the settings region alone. On 2026-12-06 its bootloader and boot selector were byte for byte those of this build and its partition table the same, which is expected while CrossPoint's branch and this port use the same toolchain. Tried that day on the one reader, which already ran this build: a read-back of the whole flash showed bootloader, partition table and firmware identical to the release, and the settings region still in use. It was not tried from the factory firmware. **On 2026-12-24 its bootloader was no longer this build's** (19,504 bytes from ESP-IDF 6.1.1, where this build's is 19,472 bytes from ESP-IDF 6.1), and that pair was tried the same day with a build on CrossInk 2.1.0, as the move from eink4plus.22 described above: the reader started and drew at its usual speed. The installer is CrossPoint Reader's and may change; if a later bootloader of its does not suit the firmware, the full image with esptool is the way that carries its own.
- **A backup without esptool.** The same site's [Advanced flash controls](https://crosspointreader.com/debug) page has `Back up full flash`, which saves the 16 MB as `flash.bin` in about 25 minutes. When it has finished the reader is left waiting for a flashing tool and does not respond; holding the power key for about 13 seconds starts it again. Its `Restore full flash` lists only Xteink readers, so writing a backup back needs esptool.
- **The SD card firmware update writes the other firmware slot.** The flash holds two (`app0` at 0x10000 and `app1` at 0x7C0000; `app1` is at 0x650000 with the table of eink4plus.22 and older) and a small boot selector at 0xe000 that says which one starts. An update from the SD card goes into the slot that is not running and switches the selector. After one, the reader may run from `app1`, and firmware written over USB to 0x10000 alone would be there but not started. Write the full image, or the firmware together with the framework's `boot_app0.bin` at 0xe000, which selects `app0` again.
- **Read the whole flash out first and keep it.** This replaces the factory bootloader, and no factory image is published for this reader:

  ```sh
  esptool --chip esp32s31 read-flash 0x0 0x1000000 metalio-factory.bin
  ```

  Read it twice and compare the two files. If the reader refuses the read, there is no way back to the factory firmware.
- The image is built for QIO flash mode, the only one the S31 Arduino libraries provide. If it does not start, the board's flash wiring may not support it.
