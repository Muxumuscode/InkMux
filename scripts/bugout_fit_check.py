#!/usr/bin/env python3
"""Bugout Ink: check on the PC that every card fits the LilyGo T5 screen, in English and Spanish.

Mirrors src/activities/bugout/BugoutPagesActivity.cpp: each step (and the Don't, Get-help and Sources screens) is
wrapped in the built-in reader font at 18 pt, then 16, 14 and 12 pt until it fits the text area whole. A screen that
does not fit even at 12 pt would go on over two pages; this script reports it as a failure.
The search is checked by test/bugout, with the reader's own code.

The page size is an estimate on the small side (portrait 540 x 960, header, title, buttons and footer taken off).
The device check, CMD:OPEN:bugoutcheck over serial, measures with the real layout and logs "BUGOUT CHECK".

Usage: python scripts/bugout_fit_check.py <folder with cards.json, cards-es.json, emergency.json> [--family bitter]
Needs Pillow (pip install pillow).
"""

import argparse
import json
import sys
from pathlib import Path

from PIL import ImageFont

ROOT = Path(__file__).resolve().parent.parent
FONTS = ROOT / "lib" / "EpdFont" / "scalableFonts"
INTER = ROOT / "lib" / "EpdFont" / "builtinFonts" / "source" / "Inter"
POINTS = [18, 16, 14, 12]
PPI = 150  # ScalableFontCompatibilityPpi: points * 150 / 72 pixels

# The T5 in portrait, with room taken for everything around the text (BugoutPagesActivity frameFor()).
SCREEN_W, SCREEN_H = 540, 960
SIDE_PAD = 20
TEXT_W = SCREEN_W - 2 * SIDE_PAD - 10  # a little narrower than the device, to be safe
HEADER_H = 110
GAP = 10
UI12_LINE, UI10_LINE = 30, 25
BUTTONS_H = 56

LABELS = {
    "en": {"step": "Step {} of {}", "dont": "Don't", "help": "Get professional help if", "sources": "Sources",
           "note": "Written with AI help from the sources above. No doctor has reviewed it. If a doctor or the "
                   "emergency operator tells you something different, do what they say.",
           "footer": "Cards of {}. No doctor has reviewed them."},
    "es": {"step": "Paso {} de {}", "dont": "No haga", "help": "Busque ayuda profesional si", "sources": "Fuentes",
           "note": "Escrita con ayuda de IA a partir de las fuentes de arriba. Ningún médico la ha revisado. Si un "
                   "médico o el operador de emergencias le dice otra cosa, haga lo que le digan.",
           "footer": "Tarjetas del {}. Ningún médico las ha revisado."},
}


def font(path, points):
    return ImageFont.truetype(str(path), points * PPI / 72)


def line_height(f):
    ascent, descent = f.getmetrics()
    return ascent + descent


def wrap(f, text, width):
    """Greedy word wrap that never drops a character, as bugoutWrap() does."""
    lines, line = [], ""
    for word in text.split(" "):
        if not word:
            continue
        test = word if not line else line + " " + word
        if f.getlength(test) <= width:
            line = test
            continue
        if line:
            lines.append(line)
        line = ""
        while f.getlength(word) > width:
            cut = 1
            while cut < len(word) and f.getlength(word[: cut + 1]) <= width:
                cut += 1
            lines.append(word[:cut])
            word = word[cut:]
        line = word
    if line:
        lines.append(line)
    return lines


def screen_lines(f, paras, bullets, width):
    out = []
    indent = f.getlength("\u2022 ") if bullets else 0
    for i, para in enumerate(paras):
        if i:
            out.append("")
        out += wrap(f, para, width - indent)
    return out


def height_of(lines, lh):
    return sum(lh // 2 if not line else lh for line in lines)


def card_screens(card, lab):
    screens = [(lab["step"].format(i + 1, len(card["steps"])), [s], False) for i, s in enumerate(card["steps"])]
    if card.get("dont"):
        screens.append((lab["dont"], card["dont"], True))
    if card.get("help"):
        screens.append((lab["help"], card["help"], True))
    screens.append((lab["sources"], list(card.get("sources", [])) + [lab["note"]], False))
    return screens


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folder")
    ap.add_argument("--family", choices=["lexenddeca", "bitter"], default="lexenddeca")
    args = ap.parse_args()
    folder = Path(args.folder)
    en = json.loads((folder / "cards.json").read_text(encoding="utf-8"))
    es = json.loads((folder / "cards-es.json").read_text(encoding="utf-8"))
    date = en.get("version", "")[:10]

    regular = FONTS / f"{args.family}_regular.ttf"
    ui12_bold = font(INTER / "Inter-Bold.ttf" if (INTER / "Inter-Bold.ttf").exists() else regular, 12)
    ui10 = font(INTER / "Inter-Regular.ttf" if (INTER / "Inter-Regular.ttf").exists() else regular, 10)
    fonts = {p: font(regular, p) for p in POINTS}

    failures = 0
    for lang in ("en", "es"):
        lab = LABELS[lang]
        sizes = {p: 0 for p in POINTS}
        screens_total = 0
        footer_lines = len(wrap(ui10, lab["footer"].format(date), SCREEN_W - 2 * SIDE_PAD))
        for base in en["cards"]:
            card = base if lang == "en" else {**es["cards"][base["id"]], "id": base["id"]}
            heading = len(wrap(ui12_bold, card["title"], SCREEN_W - 2 * SIDE_PAD))
            top = HEADER_H + GAP + heading * UI12_LINE + GAP // 2 + UI12_LINE + GAP
            bottom = SCREEN_H - GAP - BUTTONS_H - GAP - footer_lines * UI10_LINE - GAP
            body_h = bottom - top
            for label, paras, bullets in card_screens(card, lab):
                screens_total += 1
                for p in POINTS:
                    lines = screen_lines(fonts[p], paras, bullets, TEXT_W)
                    if height_of(lines, line_height(fonts[p])) <= body_h:
                        sizes[p] += 1
                        if p != POINTS[0]:
                            print(f"  {lang} {card['id']}: {label} at {p} pt")
                        break
                else:
                    failures += 1
                    print(f"  FAIL {lang} {card['id']}: {label} does not fit at {POINTS[-1]} pt (needs two pages)")
        print(f"{lang}: {len(en['cards'])} cards, {screens_total} screens; by size: "
              + ", ".join(f"{p} pt {n}" for p, n in sizes.items()))

    print("\nAll cards fit." if failures == 0 else f"\n{failures} screen(s) need two pages.")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
