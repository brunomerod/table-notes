/* config.h — runtime configuration (XDG discovery + INI parse).
 * SPDX-License-Identifier: MIT */
#ifndef TN_CONFIG_H
#define TN_CONFIG_H

#include "keymap.h"

/* Colours are stored as packed 0xRRGGBB integers, or TN_COLOR_DEFAULT (-1) to
 * mean "use the terminal's own default colour". They are applied as true 24-bit
 * RGB when the terminal supports redefinable colours (ncurses init_color),
 * falling back to the nearest basic colour otherwise. */
#define TN_COLOR_DEFAULT (-1)

typedef struct {
    /* Cell / sheet area */
    int  sheet_bg;       /* sheet-background            */
    int  font_fg;        /* font-colour (cell text)     */
    /* Column header row (A, B, C, ...) */
    int  header_bg;      /* column-header-background     */
    int  header_fg;      /* column-header-font-colour    */
    /* Line-number gutter */
    int  linenum_bg;     /* line-number-background       */
    int  linenum_fg;     /* line-number-font-colour      */
    /* Highlighted (active) cell */
    int  hl_bg;          /* highlighted-cell-background  */
    int  hl_fg;          /* highlighted-cell-font-colour */
    int  hl_bold;        /* highlighted-cell-bold (0/1)  */
    /* Status (mode) bar */
    int  status_bg;      /* status-bar-background        */
    int  status_fg;      /* status-bar-font-colour       */
    /* Column separators */
    int  sep_show;       /* column-separator: 1 shown, 0 hidden */
    char sep_char[8];    /* column-separator-char (1 glyph, may be multibyte) */
    int  sep_color;      /* column-separator-colour      */

    /* Cell padding, CSS-style, in [top, right, bottom, left] order. Left/right
     * are spaces; top/bottom are blank lines. */
    int  cell_padding[4];
    int  col_width;      /* default column content width          */
    /* Parsed but intentionally NOT honored (terminal owns these): */
    char font[64];       /* font            (ignored)             */
    int  font_size;      /* font-size       (ignored)             */
    Keymap keymap;       /* NORMAL-mode key bindings ([keymap])   */
} Config;

/* Fill cfg with defaults, then overlay any values found in the config file
 * (system then user; user wins). Always succeeds. */
void config_load(Config *cfg);

#endif /* TN_CONFIG_H */
