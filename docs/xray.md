---
title: X-Ray
nav_order: 5.5
---

# X-Ray

X-Ray shows a card about a character, a place or a term of the book when you look its name up while reading. The card holds only what the book has told up to the page you are on: who the person is at that point, their ties to people you have already met, and where they were last seen. Nothing from later pages is shown.

The data comes from a file you put beside the book. CrossInk does not create it and does not need a network connection to use it.

## The sidecar file

X-Ray uses the `kobalt-xray/1` sidecar format of the [Kobalt X-Ray plugin](https://github.com/daveallie/kobalt-plugins/tree/main/xray), so a sidecar made for Kobalt works here unchanged. That page describes the format and how to write a sidecar.

Put the sidecar in the same folder as the book. Its name is the name of the book file without its last extension, followed by `.xray.json`:

```
/Books/Count Zero.epub
/Books/Count Zero.xray.json
```

When you rename the book on the reader or in the web file manager, or a finished book goes to the `/Read` folder, the sidecar follows it. A book moved to another folder through the web file manager, WebDAV or a computer leaves its sidecar behind: move or rename the sidecar the same way.

A sidecar belongs to one edition of the book. It places every fact at a percentage of the book's words, and another edition, with a different foreword or an added preview chapter, shifts those percentages.

Only EPUB books are supported.

## Looking up a name

X-Ray answers the same **Look Up** that the [dictionary](./dictionary.md) uses, so the ways to start a lookup and to select a word or a phrase are the ones described there: holding a word on a touchscreen, **Look Up** in the reader menu, or a button assigned to it. A book with a sidecar offers **Look Up** even when no dictionary is set.

1. When the selected text is a name, a word of a name or an alias in the sidecar, and the book has introduced it by the current page, its card opens.
2. Otherwise the dictionary is searched as usual.

The same holds for a word looked up from inside a card or a definition, and for **Lookup History** opened from the book: a name in a card's Relationships opens that entry's card.

Matching ignores upper and lower case, the punctuation around the word and a trailing `'s`. When several entries answer the same word, one card shows them all, each under its name.

The first lookup in a book reads the whole sidecar to build a small index, and the first card counts the words of the book to find your position. Each takes a few seconds, once per book. Both results are stored in the `X-Ray` folder of the book's cache; clearing the book's cache removes them, and they are rebuilt when next needed. The index is also rebuilt when the sidecar's size or modification time changes. A sidecar replaced over Wi-Fi by one of exactly the same size may not be noticed when the device has no clock to stamp files with: clear the book's cache then.

## The card

The card opens in the dictionary's definition window. The title is the name of the entry, and the line under the text names **X-Ray** where a dictionary's name would be. The body shows:

- the latest summary that the current page has reached;
- **Relationships**: one line for each other entry the reader has met, with the latest state of the relationship;
- **Last seen**: the last place the entry appeared;
- a last line with the percentage of the book that the card is limited to.

The window works as it does for a definition:

- swipe up or down, or use the page buttons — next / previous page of the card
- **Back**, the close icon or a tap outside the window — close the card and return to reading
- hold a word of the card (touchscreen) or press **Confirm** and pick one (buttons) — look that word up
- **Switch Dictionary** (the **Left** button on button devices) — choose a dictionary and look the same word up there instead of in the sidecar

Like any lookup, the word is added to the book's **Lookup History**.

## What counts as read

Everything on the page you are on counts as read. The position is the share of the book's words up to the end of that page, the same measure the sidecar uses. A footnote opened as a preview does not move that position, and no card is offered while it is shown.

While a long chapter is still being laid out in the background, the number of its pages is an estimate. Until the count is exact, X-Ray assumes the chapter is a quarter longer than estimated, so a card may be a few pages behind what you have read but not ahead of it.

If the position cannot be worked out, for example because a chapter of the book cannot be read to count its words, no card is shown and the dictionary answers instead.

## Troubleshooting

- **No card for a name that should have one.** Check the sidecar's name and folder. Then check the position: a card appears only once the page you are on has reached the entry's first summary.
- **Look Up answers "Not Found" for every name.** The file may not be a `kobalt-xray/1` sidecar or may be damaged JSON; such a file is ignored. Replace it and look a name up again.
- **Cards show too much or too little.** The sidecar was probably made for another edition of the book.
