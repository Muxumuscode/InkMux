#pragma once

#include <GfxRenderer.h>

#if CROSSPOINT_HIRES_UI_ICONS

// Hi-res artwork for the UI icons, for GfxRenderer::setHiResIcons: each icon
// drawn from the same Lucide SVG at three times its 1x size, which is twice
// its drawn size on a board with a 1.5x UI scale. An icon with no row here is
// drawn by enlarging its 1x bitmap.
//
// The *2x.h and *_96.h headers are CrossPoint's, as it ships them. The
// renderer matches an icon to a row by its size and bytes, so a row only works
// where CrossInk's 1x bitmap is the one CrossPoint made the artwork for. The
// rows below are those: every other CrossInk icon (and every Tabler one) has
// no hi-res artwork yet. CrossPoint's artwork with no CrossInk icon is left
// out (its other *_96.h headers and headerIcons2x.h) or unreferenced (the
// rest of the *2x.h arrays).
//
// To cover more icons, generate their artwork with the command in the icon's
// .manifest, using three times its --sizes (24,32 becomes 72,96), and add the
// rows. cover_96.h comes from scripts/convert_icon.py with a 96 px PNG of
// book-open-filled.svg (kept in this folder) on a white background.

#include "cover.h"
#include "cover_96.h"
#include "libraryIcons.h"
#include "listIcons.h"
#include "listIcons2x.h"
#include "opdsIcons2x.h"
#include "readerToolbarIcons2x.h"

static const GfxRenderer::HiResIcon kHiResIcons[] = {
    {CoverIcon, Cover_96Icon, 32, 96},
    {icon_folder_24_bits, icon_folder_72_bits, 24, 72},
    {icon_folder_32_bits, icon_folder_96_bits, 32, 96},
    {icon_file_text_24_bits, icon_file_text_72_bits, 24, 72},
    {icon_file_text_32_bits, icon_file_text_96_bits, 32, 96},
    {icon_image_24_bits, icon_image_72_bits, 24, 72},
    {icon_image_32_bits, icon_image_96_bits, 32, 96},
    {icon_book_24_bits, icon_book_72_bits, 24, 72},
    {icon_book_32_bits, icon_book_96_bits, 32, 96},
    {icon_file_24_bits, icon_file_72_bits, 24, 72},
    {icon_file_32_bits, icon_file_96_bits, 32, 96},
    {icon_wifi_24_bits, icon_wifi_72_bits, 24, 72},
    {icon_wifi_32_bits, icon_wifi_96_bits, 32, 96},
    {icon_radio_tower_24_bits, icon_radio_tower_72_bits, 24, 72},
    {icon_radio_tower_32_bits, icon_radio_tower_96_bits, 32, 96},
    {icon_bookmark_24_bits, icon_bookmark_72_bits, 24, 72},
    {icon_bookmark_32_bits, icon_bookmark_96_bits, 32, 96},
    {icon_usb_24_bits, icon_usb_72_bits, 24, 72},
    {icon_usb_32_bits, icon_usb_96_bits, 32, 96},
    {icon_book_open_24_bits, icon_book_open_72_bits, 24, 72},
    {icon_book_open_32_bits, icon_book_open_96_bits, 32, 96},
    {icon_trash_2_24_bits, icon_trash_2_72_bits, 24, 72},
    {icon_trash_2_32_bits, icon_trash_2_96_bits, 32, 96},
    // libraryIcons.h has refresh-cw at 32 px only.
    {icon_refresh_cw_32_bits, icon_refresh_cw_96_bits, 32, 96},
    // The same Lucide icons under CrossPoint's names: chevrons-left and
    // chevrons-right (its page-first / page-last), menu (its reader-contents)
    // and ellipsis (its reader-more, 24 px only).
    {icon_arrows_left_24_bits, icon_page_first_72_bits, 24, 72},
    {icon_arrows_left_32_bits, icon_page_first_96_bits, 32, 96},
    {icon_arrows_right_24_bits, icon_page_last_72_bits, 24, 72},
    {icon_arrows_right_32_bits, icon_page_last_96_bits, 32, 96},
    {icon_menu_24_bits, icon_reader_contents_72_bits, 24, 72},
    {icon_ellipsis_24_bits, icon_reader_more_72_bits, 24, 72},
};

#endif  // CROSSPOINT_HIRES_UI_ICONS
