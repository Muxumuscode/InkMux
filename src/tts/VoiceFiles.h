#pragma once
// The offline voice's two files, read from the SD card (2026-12-27): VOICE_DIR/atom.gguf (0.24 MB) and
// VOICE_DIR/lexicon.alx (8.3 MB). The speech engine opens them with fopen(), and this firmware's SD card is not in the
// C library's file system, so they are mounted at VOICE_FS_BASE, read only, with a cache in PSRAM: the lexicon is
// looked up word by word in many small reads. Zentalio keeps the same files in a flash partition of their own, which
// costs the second firmware slot and with it updates over Wi-Fi.
constexpr char VOICE_DIR[] = "/.crossmux/voice";
constexpr char VOICE_FS_BASE[] = "/voice";

bool voiceFilesPresent();  // both files are on the card, with the right sizes
bool voiceFilesMount();    // safe to call again
void voiceFilesRelease();  // drops the cache; every file must be closed
