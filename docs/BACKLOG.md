# InkMux backlog

The one live backlog for InkMux (the LilyGo T5-4.7 S3 build) and its MiniMux reading companion. It replaces the separate
files that were in `docs/backlog/` (merged here on 2026-12-24; git history keeps them) and the private audit plan. Items were
checked against the code on 2026-12-24; `[checked]` marks a status read from the code, not remembered.

The MiniMux brain is the owner's private service; its own backlog lives with it. Bugout Kit's half of Bugout Ink is in
[Muxumuscode/Bugout-Kit `docs/BACKLOG.md`](https://github.com/Muxumuscode/Bugout-Kit/blob/main/docs/BACKLOG.md).

## 1. Next up

1. **Try the story so far on the T5** (InkMux Prime): in a book MiniMux has not read, open Ask MiniMux, pick *Catch up
   this book* and *Catch up now* (`feat/catch-up`, brain Maxmetrics-Daahboard#65). Then check *Story so far*, the
   offline *What's going on?* and *Who are these characters?*, the Previously page (Settings > MiniMux > Previously
   Page), *Sync Now* (Settings > MiniMux, and Home's Ask MiniMux menu) and the rest of the Settings > MiniMux tab. Watch the "story" rows in the Link app's Costs screen for the real cost.
2. **Try on the T5 what is built but not seen** (merged in InkMux#4): hearts on rated Library rows, *Mark as Finished*
   asking where the book was read, and Library plus Browse Files both in the Dashboard dock.
3. **Small follow-ups to the ratings work** (not built) [checked]:
   - Books marked *read on another device* show no finished mark in the Library and are not hidden by *Hide Finished
     Books*, because those read the reader's own completion flag.
   - Hearts show in the Library list only, not the grid.
   - Ask MiniMux is in the EPUB reader only, not the XTC reader.

## 2. MiniMux reading companion

Built and live [checked]: Ask MiniMux (presets, typed questions, Ask more, shortcut, answers in the book's look, cost line),
book ratings, the library sync (after each Ask and at sleep), and *What should I read next?* (next in the series, then a change
of pace; anything once a series is done).

The owner's rules: books read on another reader are marked and rated from the Library; new books are rated at the end of the
book; nothing depends on highlights (the owner does not highlight); recommendations always offer the next book of the series
plus a change of pace.

Ideas, most promising first (the first one is built, see Next up):
1. **A reading memory per book** (built 2026-12-24): see Done. Still open: a shorter passage in each online Ask now that
   the memory carries the earlier story, which would make every Ask cheaper.
2. **Taste from how you read:** pace, skimmed pages, dropped books, re-reads and dictionary lookups, sent with the library
   sync; ratings confirm or correct it.
3. **Tiny check-ins at natural moments:** an ignorable "Hooked / OK / Dragging" strip at some chapter ends, one question
   picked by MiniMux at the end of a book, "Still reading this?" after three weeks untouched. A "pending questions" list on
   the brain that the reader picks up with each sync.
4. **The next book shows up by itself:** when the next book of a series is not on the reader, say so and fetch it from the
   owner's own Calibre/OPDS server or a free catalogue (legal sources only), into a "MiniMux picks" folder.
5. **Reading in the rest of the day:** time left in the chapter or book in the morning brief, books that fit a trip on the
   calendar, lighter picks late at night.
6. **Talking about a book after finishing it:** spoilers allowed. Two readers in one home, each with their own brain, could
   share a "we both read it" discussion while keeping each person's memory private.
7. **Words and languages:** dictionary lookups as a word list and short quizzes; help with Spanish passages.
8. **Pictures on e-ink:** character maps, family trees and timelines drawn by the brain as pages.
9. **A face that remembers:** the MiniMux face on the sleep screen with one line it noticed.

Keep it private: everything stays in the owner's brain, MiniMux Link gets a "What MiniMux knows about my reading" page with
delete, nudges are rare and can be turned off, and the cost log shows what each feature costs.

Open questions and checks:
- Not measured: free heap with a book open during an Ask (the Ask restarts into a network mode, so the reader's RAM is free).
- No offline queue: a question asked without Wi-Fi is not saved for later.
- Test plan not run: ten lookups in English and Spanish on a real book, time from tap to answer, and the brain's reading
  memory checked after a week.

**For other InkMux users** (not a priority): an "assistant provider" setting (the owner's service, any OpenAI-compatible
endpoint such as OpenRouter, or a webhook), a small reference proxy so the device holds only a revocable token, a local reading
journal on the SD card for memory without any service, off by default with a clear notice that page text leaves the device.
Voice only on boards with a microphone: the Metalio E-Ink 4 Plus (section 7).

### MiniMux for anyone: an OpenRouter key instead of the brain (built 2026-12-24, not yet run on an X4)

**Status:** built in `src/minimux/Direct.cpp` (the OpenRouter client and the question prompts) and
`StoryMemory::directSleep` / `directCatchUp` (chapters read on the device, one call each, streamed from the EPUB as
text so a chapter's markup never sits in RAM). The key goes in from the web settings page into
`/.crossmux/openrouter.json`; Settings > MiniMux has Model and Check Key. `env:default` (X4) builds at 97.0% flash.
Chapter text per call: 40 KB with PSRAM, 20 KB without. Not yet seen: any call on an X4 (free heap during the sleep-time
story call is the risk: the log line "Sleep story: Wi-Fi 1, free=... maxAlloc=..." shows it), and a real key end to end.
Steps 1-6 below are done, with these differences: the key file is separate from `minimux.json`; there is no Service
choice (Prime with the brain file uses the brain, anything else with a key uses OpenRouter); *What should I read next?*
sends the titles MiniMux has a memory of, not the SD library. Step 7 (the X4 test) is open.
2026-12-27: OpenRouter withdrew Gemini 2.5 Flash; the second choice is now Gemini 3.1 Flash Lite, and a withdrawn built-in
model hands over to the other one (`chat()` in `Direct.cpp`). A daily check outside this repo watches both names. The
handover has not been seen with a real key.

Plan as written before the build:

Goal: the same reading companion for someone who has no MiniMux brain, only their own OpenRouter API key. First test: an
original Xteink X4 (`env:default`: ESP32-C3, no PSRAM, about 380 KB of RAM, a 6.4 MB app slot) that never talks to the
brain. Today every MiniMux feature goes through the brain, which builds the prompts, calls OpenRouter, reads chapters
into the story memory in the background and keeps the cost log [checked: `minimux/AskMini.cpp`, `SleepSync.cpp` only
post to the configured brain URL].

Already device-side, so it carries over as is: the Settings > MiniMux tab, the story files on SD, where you left off, the
Previously page, and the offline *Story so far* / *What's going on?* / *Who are these characters?* screens.

To build:
1. **A Service choice in Settings > MiniMux:** MiniMux brain, or OpenRouter. The key and the model go in
   `/.crossmux/minimux.json` (`"openrouter_key"`, `"model"`, default a cheap model such as `google/gemini-2.5-flash-lite`).
   The key is pasted in the File Transfer web page, not typed on the reader, and never shown on screen. Suggest an
   OpenRouter key with a credit limit as the spending cap.
2. **The prompts on the reader:** move the reading prompt, the presets and the story prompts (chapter digest, this chapter
   so far) into `lib/MiniMux`, so both builds share them. Call `https://openrouter.ai/api/v1/chat/completions` directly and
   read `choices[0].message.content` and `usage.cost`.
3. **Story memory without the brain:** nobody reads chapters in the background, so at sleep the reader waits for each
   reply itself (about 5-15 s of Wi-Fi per chapter): one chapter per sleep, the memory kept only on SD.
4. **What only the brain does today:** library sync and recommendations across devices (instead: send the SD library list
   with *What should I read next?*), the cost log in the Link app (instead: a running total on MiniMux Status), and
   anything tied to the owner's services (not offered).
5. **The original X4's limits:** read chapter text in 8-12 KB pieces straight from the EPUB instead of a whole chapter in
   PSRAM; do each call in the network boot like Ask does today, so TLS has the RAM; check `env:default`'s flash budget and
   that MiniMux works there at all (it compiles in CI but was never run on an X4).
6. **Privacy note in the setup:** the book text goes straight to OpenRouter and the model's provider.
7. **Test on the X4:** setup with only a key, an Ask, a few sleeps of story memory, the Previously page, and the cost
   on MiniMux Status.

## 3. Bugout Ink: the Bugout Kit emergency kit on e-paper (first version merged 2026-12-26, #14)

**Built (first version, running on the T5):** Bugout on Home (the rucksack, `components/BugoutIcon.h`; the dock now
holds 10), with Emergency Cards (emergencies first, then the rest, in the files' order), Search, Emergency Numbers for
a chosen country, the card language (English or Spanish, apart from the reader's language) and About These Cards.
A card is one step per screen in the built-in reader font at 18 pt, dropping to 16, 14 or 12 pt only when a step does
not fit whole, then Don't, Get professional help if, and Sources with Bugout Kit's note that no doctor has reviewed
it. Every screen shows the cards' date and "No doctor has reviewed them". Search uses Bugout Kit's own word rules
(`keys`, `loose`, `unless`; not `signs`) over both languages, plus partly typed words; no match says *Not covered*.
A missing or damaged file is named on screen and no card is shown. Files: `cards.json`, `cards-es.json` and
`emergency.json` in `/bugout/`; choices in `/.crossmux/bugout.json`. LilyGo builds only
(`INKMUX_BUGOUT`).
Checks: `scripts/bugout_fit_check.py <folder>` on the PC (all 486 screens per language fit), and
`CMD:OPEN:bugoutcheck` on the device, which logs `BUGOUT CHECK`. On the T5 every screen fits on one page; 43 English and
23 Spanish ones are below 18 pt, 12 pt at the smallest. Dev screens: `CMD:OPEN:bugout`, `bugoutnumbers[:<n>]`,
`bugoutcard<n>[en|es][@<screen>]`, `bugoutsearch:<words>`.
Still open: the country list is long to scroll (248 rows; no jump by letter); then the rest of the order below.


Bugout Kit is an offline emergency kit for PCs, Android phones and a USB drive: checked first-aid and disaster cards in
English and Spanish (`mux/web/cards.json`), emergency numbers for every country (`mux/web/emergency.json`), a Kiwix library,
an on-device AI that cites its sources, a vault, maps and mesh radio. Most of it is too big for an ESP32, but the parts that
matter most in an emergency are small text, and e-paper keeps its image with no power: a dead battery still leaves a CPR card
or a family contact sheet readable.

Shape: the PC does the heavy work; the reader only shows things.
1. **Bugout writes an "Ink pack"** to `/bugout/` on the SD card: the cards, the numbers table, the go-bag checklist, an
   optional family sheet, a few survival and medical books as EPUB, and a keyword index built on the PC.
2. **A Bugout entry on Home** with its own icon. It opens: **Cards** (big type, one step per screen, urgent ones first, each
   with its checked date; no network or AI); **Search** ("snake", "quemadura") through the prebuilt index, reusing the cards'
   `keys`; **Numbers** for a chosen country; a **go-bag checklist** saved to SD with a "last checked" reminder; the pack's
   **books** in the normal reader; and Ask MiniMux only when online, labeled "online, not verified".
3. **Emergency sleep screen:** the family sheet, the CPR card or a "found this device?" note.
4. **Shortcut:** "Bugout" in the shortcut action list, so a button combo opens the cards from anywhere.

The icon: a rucksack after the Bugout Android app icon (`android/app/src/main/res/drawable/ic_fg.xml`), drawn in code like
the MiniMux face (`src/components/MiniMuxFace.h`), as `UIIcon::Bugout` in the Dashboard dock, Lyra and Lyra Carousel themes.
One colour, so it works at 24, 32 and 48 px. The dock holds 9 icons and the most it needs today is 9, so Bugout needs the
dock capacity raised to 10 and a check that the icons still fit.

Safety rules: the device never writes medical text of its own; a search that finds nothing says "Not covered"; the family
sheet is unencrypted on the card, so it is opt-in with a warning to leave IDs and passwords out.

Limits: content lives on SD (the app slot is about 88% full); Kiwix ZIM files are not read on the device; on the X4 (no
PSRAM), cards, numbers and EPUBs only; mesh texting over Bluetooth later.

**Keeping the cards current (built 2026-12-26; the cable way worked on the T5 2026-12-27).** The cards are not in the firmware: the app slot is
nearly full, and every correction would need a firmware update.
1. **Update Cards** in the Bugout menu (`BugoutUpdateActivity`, its own network boot) reads the tag of Bugout Kit's newest
   release and gets `pack.json` and the three files at that tag, checking the server's certificate. The menu row shows the
   version, and says when the cards are over 6 months old (needs the clock).
2. **From Bugout Kit, for no internet:** *Tools > Update my reader* in the PC app, by USB cable or SD card.
3. **One way in (`src/bugout/BugoutUpdate.cpp`):** both write to `/bugout-new`, `pack.json` last. `installWaiting()` checks size
   and SHA-256, reads the whole set, then swaps the folders. A damaged set is refused, an older one is not taken, and a power
   cut during the swap leaves a whole set.
4. **Same question, same card:** the search now uses `signs`, `over` and `instead` like Bugout Kit. `test/bugout` runs every
   question of Bugout Kit's test files, English and Spanish, through the reader's own code, and tries a power cut at every
   step of the swap. CI runs it here and in Bugout Kit.
5. **Still open:** try the Wi-Fi and SD card ways on the T5; the phone app's button.
Bugout is now on Home in every LilyGo build, because Update Cards can get the files.

Order: cards and numbers from `cards.json` and `emergency.json` copied by hand, with the Home entry and icon; the emergency
sleep screen; the Ink pack export on Bugout's side, with the card updates above; the checklist and family sheet; the shortcut.

## 4. Reading pace and speed

Built in 2.0.0.7 [checked]: a recent pace (`ReadingPace::nextMillis`: warm-up 3 pages, adapt 1/25, clamp 1/3x to 3x) that
drives time left, a steady time-left display (`ReadingPace::steadySeconds`: counts down by the minute, only rises past 5% or
a minute), and the Dashboard title readout with an arrow past 10% from the lifetime average.

Open:
- **Persist the stable-page-number pace** (`StableReadingPace` still resets on every open). Needs a stats format change;
  fold it into the CrossInk 2.1 stats format change below, so the format changes once.
- **At the CrossInk 2.1 merge:** CrossInk added words per minute (`BookReadingSpeed`, stats slots 8 to 11), display only.
  1. Keep InkMux's recent pace for time left; resolve `EpubReaderActivity.cpp`, `BookReadingStats`, `ReadingPace.h`, the
     host tests and `SimulatorSmokeTest.cpp` in InkMux's favour on the pace and time-left paths, and take CrossInk's word
     counting and `BookReadingSpeed` alongside.
  2. Show CrossInk's Est. WPM in the Dashboard stats row; keep two-decimal pages/min in Book Stats.
  3. Switch the title readout to a recent words per minute (same 1/25 nudge) with the arrow against the lifetime WPM; fall
     back to pages per minute where WPM is off (CJK and Thai).
  4. Re-test on the T5: time left steady across reopen, WPM after the warm-up, the arrow.

## 5. Device checks still to do

- **Power Off and the clock:** power off overnight, then check whether the PCF8563 kept time. If it resets, show "Clock not
  set" and offer NTP.
- **Waveform:** confirm upstream's T5 waveform on the glass; compare with Aurora's vendor waveform if text looks soft.
- **Home-pad guard:** the 300 ms guard after a screen contact also drops a real Home tap right after a page turn. If Home
  feels unresponsive, drop it to 150-200 ms (the log line `Ignored a Home-key tap...` shows it happening).
- **InkMux Games:** Continue after quitting shows a broken screen in *Big2Small* (save-state restore with that game's
  raster effects; battery saves are fine). Real-finger touch, speed and ghosting not checked yet.
- **Flip case:** designed (OpenSCAD, TPU bumper and a reversible rigid lid), not printed. Test print, then tune `fit` and
  `snap_ridge`.

## 6. Feature ideas (not started)

Ranked by usefulness per KB of flash. [checked 2026-12-24: none of these has code yet.]
- **Reading goals:** a yearly book goal and daily minutes, as a ring on the Dashboard totals row and the sleep strip.
  `GlobalReadingStats` has the numbers; mostly UI.
- **Word Deck:** flashcards from the dictionary lookup history (`LookedUpWordsActivity`), spaced repetition, a streak next
  to the reading streak. Pairs with CrossInk 2.1's vocabulary history.
- **Morning wake card:** the PCF8563 alarm wakes the T5 at a set time for about 2 s to redraw the sleep screen with the date,
  streak and pages left in the chapter. Optional Wi-Fi extra: a weather line and today's calendar.
- **Standby-days estimate** on the Battery screen from the gauge's average current, plus last night's sleep drain.
- **Night schedule:** dim the frontlight or switch on Night Mode after a set hour.
- **CBZ/CBR comics and manga:** the 16-gray 960x540 panel suits them; PSRAM-decoded JPEG pages with tap zones and zoom.
- **Library collections:** shelves ("Spanish", "To read") instead of one long list.
- **Partner progress:** with another CrossPoint-family reader on the same book, "on chapter 12 (64%)" and "Jump to their
  page", using the existing nearby sync.
- **Grayscale photo frame** sleep mode from `/photos/`.
- **E-ink-native games** in InkMux Games (sudoku, chess, minesweeper, solitaire, nonograms): no InkMux flash.
- **Read-later articles** as an SD plugin (Wallabag, Instapaper or RSS to EPUB).
- **BLE page-turn remote:** large (+150-250 KB for NimBLE), only if flash allows.
- **Dock items cached** in `onEnter()` instead of rebuilt on every `loop()` and `render()` (tidiness, not speed).

**Making InkMux easy to find and use** (2026-12-26):
- The README offers InkMux Games, but its repository is private and the release has no Games file. Release the `.bin` (checking
  its licences first), or say it isn't available yet.
- Turn on GitHub Issues for this repository: people have nowhere to report a problem. The owner decides.
- The next release should carry MiniMux on your own key and the Bugout cards; v2.1.0.1 has neither in the public build. Then
  update the README's *Works with* and the projects page.

Dropped: highlight-based ideas (a highlight quote sleep screen, highlights export), because the owner does not highlight. USB
Drive mode on the T5 (it cost 44 KB of internal RAM and long chapters failed).
Dropped by the owner 2026-12-26: Sajin Genzo photos as sleep screens, and the Bitcoin risk number on the sleep screen.

## 7. InkMux on the Metalio E-Ink 4 Plus (started 2026-12-27)

The owner's reader is on its way (early or mid January). The plan, asked for by the owner: InkMux on it, with spoken
questions, web search by voice, and text to speech. It is a different machine from the plain Metalio E-Ink 4: ESP32-S31,
16 MB flash and PSRAM, 1216x684 with 16 grays, touch, volume and bezel keys, and a microphone and speaker behind a
Bluetooth audio chip. `docs/metalio-eink4-plus.md` has the details, from the port InkMux took over.

**Built, not run on a reader:**
1. The port: [glaucon1984/crossink-xray](https://github.com/glaucon1984/crossink-xray) (MIT), CrossInk 2.1.0 like InkMux, in
   daily use on its author's reader. Builds: `metalio_eink4_plus` (public) and `metalio-prime` (the owner's). It needs its
   own PlatformIO folder, apart from the T5's.
2. MiniMux by voice (`src/minimux/Voice.h`): *Ask by voice* in Ask MiniMux, in a book and on Home. It records up to 15
   seconds, sends the recording with the page, shows the answer and says it. *Ask more* goes on by voice. Settings >
   MiniMux > Speak Answers. On InkMux Prime the brain answers, and searches the web when a question needs it; on an
   OpenRouter key the model hears the recording itself, without web search.

3. **Dictation** (asked for by the owner, 2026-12-27: typing on e-paper is slow): *Speak* above the keys on every text
   keyboard, not on password or web address fields. What was heard goes into the field. Needs Wi-Fi.
4. **Talking to MiniMux with one press** (same day): the Ask MiniMux shortcut starts listening, from a book or Home, and
   holding Select in a book does the same. Settings > MiniMux > MiniMux Key puts the menu back.
5. **Books read aloud, with both voices** (the owner's decision, 2026-12-27: mostly used without Wi-Fi, and there must always
   be a voice): More > Read Aloud (`src/tts`). Online: MiniMux's natural voice, about $0.99 per million characters on an
   OpenRouter key, roughly $0.50 for a novel. Offline: a voice on the reader, free, plainer, English only, from Zentalio
   (mikstraz/Zentalio). Settings > MiniMux > Reading Voice: Automatic (online with Wi-Fi, else offline, changing over in
   the middle of a page), On the Reader, MiniMux. The page turns by itself; Select pauses, Back or a page turn stops.
   Zentalio keeps the offline voice in flash and gives up the second firmware slot for it. InkMux reads it from the SD
   card, so updates over Wi-Fi stay: `scripts/metalio/get_offline_voice.py E:\` puts the 8.5 MB there.

**When the reader arrives, in this order:**
1. **Before anything else, copy its whole flash twice and compare** (about 25 minutes each). No factory image is published, and
   the copy is the only way back. It holds the Wi-Fi password, so it is private: never in a repository.
2. Write down the exact variant (with or without 4G) and the factory firmware version.
3. Flash the full InkMux image, then check the screen, touch, every key, the light, sleep and wake, the SD card, a book.
4. Voice: the log says how loud the recording was (`VOICE`), and how long until the first sound. Set the volume by ear.
   The SDK's audio driver for this reader has only been tested on a computer, so expect to fix something here.
   Then Read Aloud: with Wi-Fi, without it, and turning Wi-Fi off in the middle of a page. Watch for gaps between
   sentences offline: the voice files come from the SD card, which nobody has timed.
5. Then the update over Wi-Fi and the Bugout cards.

**Still to build:**
- Reading aloud: mark the sentence being read; a Spanish offline voice (the one there is speaks English only); a Read aloud
  button on Home; put the voice files on the card from the reader itself.
- Web search for spoken and typed questions on an OpenRouter key.
- Font, hyphenation and language downloads made for this screen: the port takes them from its author's repository. InkMux
  leaves that out until it has its own copies.
- **Move to CrossInk's official support for this reader** (approved by the owner, 2026-12-29). CrossInk added the Metalio
  E-Ink 4 Plus to its `development` branch on 2026-12-25 and 26, after v2.1.0: the next pages prepared while reading,
  better touch, larger settings tabs, no flash when the light drawer opens. CrossPoint merged its own support on
  2026-12-26 (its pull request 4277). At CrossInk's next release, merge it, take its Metalio code in place of the port
  above, and keep InkMux's voice features (`src/minimux`, `src/tts`) on top. The flash layout is the same in all three,
  so that part does not change. Before starting, check whether the release is out and compare the audio driver, which
  only the port may have. If the reader arrives first, start with the port. Read in their notes only, not tried.
- A CI build for the Metalio, and its files in the release.
- Newer panel and touch fixes in FreeInk SDK's main branch (four files clash with the port's; compare on the reader).

## Done (for reference)

- 2026-12-24: CrossMux renamed InkMux (GitHub `Muxumuscode/InkMux`; the old name clashed with `0x1abin/crossmux`). Two
  builds from one repo: InkMux (`env:lilygo`, public) and InkMux Prime (`env:lilygo-prime`, the owner's, with MiniMux).
  Kept on purpose: the `/.crossmux/` SD folder, the NVS key `crossmux`, the `crossmux-t5` device id, the
  `CROSSMUX-GAMES-IMAGE:1` tag and the Games repo's name (`Muxumuscode/CrossMuxGames`). Both builds can still rate
  books (end of a book, and Library > long-press > *Rate this book*). First release under the new name: v2.1.0.1.

- 2026-12-24, story so far (`feat/story-so-far`, brain Maxmetrics-Daahboard#59): at sleep the T5 sends the current EPUB's
  finished chapters and the chapter being read; MiniMux keeps a spoiler-safe recap, people, places and things, and "this
  chapter so far". All shown offline: *Story so far*, *What's going on?* and *Who are these characters?* (with *Ask
  online*), and a Previously page with where you left off, after 1 hour to 1 week away (default 3 hours).
- 2026-12-24, InkMux#6: merged CrossInk v2.1.0 (and its SDK). The KOSync Auto-push plugin is uninstalled; CrossInk's
  built-in Sync on Sleep replaces it and shares the MiniMux sleep sync's Wi-Fi.

- 2026-12-24, InkMux#4: Ask MiniMux; book ratings with hearts; *Mark as Finished* on this or another device; library sync
  after each Ask and at sleep; *What should I read next?*; the cost line; Library and Browse Files in the dock; the
  ink-drop charging badge. The KOSync Auto-push plugin was checked working next to the sleep sync.
- 2.0.0.7: the recent reading pace and steady time left.
- 2.0.0.5: Year in Reading. 2.0.0.4 and later: safe mode, installing InkMux Games from SD, the Games slot and Home entry,
  Power Off on auto-sleep, the Battery screen, list themes filling the tall screen, Spanish strings, a Games line in About.
- Audit fixes: serial screen commands only on Home, the default branch is `main`, the old cloud branch is gone, the touch
  fix is in the SDK fork, the sleep preview restores inversion, release builds log at level 1 [all checked].
