/* ui.c — ncurses rendering: grid, headers, status line, wrapping.
 * SPDX-License-Identifier: MIT */
#include "ui.h"

#include <ctype.h>
#include <ncurses.h>
#include <stdlib.h>
#include <string.h>

#define PAIR_CELL    1   /* cell text on sheet background          */
#define PAIR_HEADER  2   /* column-letter header row               */
#define PAIR_CURRENT 3   /* highlighted (active) cell              */
#define PAIR_LINENUM 4   /* row-number gutter                      */
#define PAIR_STATUS  5   /* bottom status / mode bar               */
#define PAIR_SEP     6   /* column separator glyph on sheet bg     */

/* Map a packed 0xRRGGBB colour (or TN_COLOR_DEFAULT) to an ncurses colour
 * number usable in init_pair. On terminals that can redefine colours we
 * allocate a fresh palette slot per distinct RGB via init_color (true 24-bit);
 * otherwise we approximate to the nearest of the 8 basic colours. */
static int rgb_to_term(int rgb) {
    if (rgb < 0) return -1;                    /* terminal default */

    if (!can_change_color() || COLORS < 16) {  /* fallback: nearest basic 8 */
        int r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
        return (r >= 128 ? COLOR_RED : 0) |
               (g >= 128 ? COLOR_GREEN : 0) |
               (b >= 128 ? COLOR_BLUE : 0);
    }

    static struct { int rgb, idx; } cache[64];
    static int ncache = 0, next_idx = 16;      /* keep the standard 0..15 */
    for (int i = 0; i < ncache; i++)
        if (cache[i].rgb == rgb) return cache[i].idx;
    if (next_idx >= COLORS || ncache >= (int)(sizeof(cache)/sizeof(cache[0])))
        return -1;                             /* out of slots: fall back */
    int idx = next_idx++;
    int r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    init_color((short)idx, (short)(r * 1000 / 255),
               (short)(g * 1000 / 255), (short)(b * 1000 / 255));
    cache[ncache].rgb = rgb;
    cache[ncache].idx = idx;
    ncache++;
    return idx;
}

void ui_col_label(int col, char *buf, size_t bufsz) {
    char tmp[16];
    int n = 0;
    col += 1; /* 1-based for the bijective base-26 scheme */
    while (col > 0 && n < (int)sizeof(tmp)) {
        int rem = (col - 1) % 26;
        tmp[n++] = (char)('A' + rem);
        col = (col - 1) / 26;
    }
    size_t j = 0;
    while (n > 0 && j + 1 < bufsz) buf[j++] = tmp[--n];
    buf[j] = '\0';
}

int ui_parse_cell(const char *s, int *row, int *col) {
    if (!s) return -1;
    while (*s == ' ' || *s == '\t') s++;
    int c = 0, have_letters = 0;
    while (isalpha((unsigned char)*s)) {       /* column letters (bijective 26) */
        c = c * 26 + (toupper((unsigned char)*s) - 'A' + 1);
        s++; have_letters = 1;
    }
    if (!have_letters || !isdigit((unsigned char)*s)) return -1;
    int r = 0;
    while (isdigit((unsigned char)*s)) { r = r * 10 + (*s - '0'); s++; }
    while (*s == ' ' || *s == '\t') s++;
    if (*s || r < 1) return -1;                /* trailing junk or row 0 */
    *col = c - 1;
    *row = r - 1;
    return 0;
}

/* ---- line wrapping ------------------------------------------------ */

typedef struct { char **v; int n, cap; } Lines;

static void lines_push(Lines *L, const char *s, int len) {
    if (L->n + 1 > L->cap) {
        int nc = L->cap ? L->cap * 2 : 8;
        char **nv = realloc(L->v, nc * sizeof(char *));
        if (!nv) return;
        L->v = nv; L->cap = nc;
    }
    char *p = malloc(len + 1);
    if (!p) return;
    memcpy(p, s, len); p[len] = '\0';
    L->v[L->n++] = p;
}

static void lines_free(Lines *L) {
    for (int i = 0; i < L->n; i++) free(L->v[i]);
    free(L->v);
    L->v = NULL; L->n = L->cap = 0;
}

/* Byte length of the UTF-8 character starting at lead byte c. */
static int utf8_len(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c >> 5) == 0x6)  return 2;
    if ((c >> 4) == 0xE)  return 3;
    if ((c >> 3) == 0x1E) return 4;
    return 1;                                    /* invalid lead / stray byte */
}

/* Word wrap used for both display and editing. Breaks at word boundaries
 * (never mid-character), hard-splitting only words wider than the column;
 * spaces are preserved. Widths/columns are counted in *display columns* (one
 * per UTF-8 character) so multi-byte text (accents, etc.) lines up — the line
 * buffer still holds all the bytes. If cursor_byte >= 0 and cur_line/cur_col
 * are non-NULL, reports the cursor's (line, display-column). Always yields
 * >= 1 line. */
static void wrap_text(const char *text, int width, int cursor_byte,
                      Lines *L, int *cur_line, int *cur_col) {
    if (width < 1) width = 1;
    int len = (int)strlen(text);
    char *line = malloc((size_t)width * 4 + 8);  /* up to 4 bytes per column */
    int blen = 0, vcol = 0, ln = 0;              /* bytes / display-cols / line */
    if (cur_line) *cur_line = 0;
    if (cur_col)  *cur_col = 0;

    #define REC(idx) do { \
        if (cursor_byte == (idx)) { \
            if (cur_line) { *cur_line = ln; } \
            if (cur_col)  { *cur_col = vcol; } \
        } } while (0)
    #define PUSH() do { lines_push(L, line, blen); ln++; blen = 0; vcol = 0; } while (0)
    #define PUTCH(k) do { int _cl = utf8_len((unsigned char)text[k]); \
        for (int _b = 0; _b < _cl && (k)+_b < len; _b++) line[blen++] = text[(k)+_b]; \
        vcol++; } while (0)

    int i = 0;
    while (i < len) {
        unsigned char c = text[i];
        if (c == '\n') { REC(i); PUSH(); i++; continue; }
        if (c == ' ') {
            if (vcol >= width) { PUSH(); REC(i); i++; continue; } /* fold space */
            REC(i); line[blen++] = ' '; vcol++; i++;
            continue;
        }
        /* a word: scan to next space/newline, counting display columns + bytes */
        int ws = i, j = i, vis = 0;
        while (j < len && text[j] != ' ' && text[j] != '\n') {
            j += utf8_len((unsigned char)text[j]); vis++;
        }
        if (vis > width) {                       /* word wider than a line */
            int k = ws;
            while (k < j) {
                if (vcol >= width) PUSH();
                REC(k); PUTCH(k);
                k += utf8_len((unsigned char)text[k]);
            }
            i = j; continue;
        }
        if (vcol > 0 && vcol + vis > width) PUSH();   /* wrap before the word */
        int k = ws;
        while (k < j) { REC(k); PUTCH(k); k += utf8_len((unsigned char)text[k]); }
        i = j;
    }
    REC(len);                                     /* cursor at end of text */
    lines_push(L, line, blen);
    free(line);
    #undef REC
    #undef PUSH
    #undef PUTCH
    if (L->n == 0) lines_push(L, "", 0);
}

/* ---- init / teardown --------------------------------------------- */

void ui_init(const Config *cfg) {
    initscr();
    raw();
    keypad(stdscr, TRUE);
    noecho();
    set_escdelay(25);

    if (has_colors()) {
        start_color();
        use_default_colors();
        init_pair(PAIR_CELL,    (short)rgb_to_term(cfg->font_fg),
                                (short)rgb_to_term(cfg->sheet_bg));
        init_pair(PAIR_HEADER,  (short)rgb_to_term(cfg->header_fg),
                                (short)rgb_to_term(cfg->header_bg));
        init_pair(PAIR_CURRENT, (short)rgb_to_term(cfg->hl_fg),
                                (short)rgb_to_term(cfg->hl_bg));
        init_pair(PAIR_LINENUM, (short)rgb_to_term(cfg->linenum_fg),
                                (short)rgb_to_term(cfg->linenum_bg));
        init_pair(PAIR_STATUS,  (short)rgb_to_term(cfg->status_fg),
                                (short)rgb_to_term(cfg->status_bg));
        init_pair(PAIR_SEP,     (short)rgb_to_term(cfg->sep_color),
                                (short)rgb_to_term(cfg->sheet_bg));
        /* Paint the whole window with the sheet background so empty areas and
         * inter-column gaps are themed; header/gutter/status overpaint it. */
        bkgd(' ' | COLOR_PAIR(PAIR_CELL));
    }
}

void ui_teardown(void) {
    endwin();
}

/* ---- drawing ------------------------------------------------------ */

static int digits(int n) {
    int d = 1;
    while (n >= 10) { n /= 10; d++; }
    return d;
}

/* Content width (characters) of a column: its per-column override, or the
 * configured default, clamped to a sane range. */
static int col_content_w(App *app, int c) {
    int w = sheet_col_width(app->sheet, c);
    if (w <= 0) w = app->cfg.col_width;
    if (w < 3)   w = 3;
    if (w > 200) w = 200;
    return w;
}

/* On-screen width of a column's cell field (left + content + right padding). */
static int col_cell_w(App *app, int c) {
    int pl = app->cfg.cell_padding[3];   /* left  */
    int pr = app->cfg.cell_padding[1];   /* right */
    return pl + col_content_w(app, c) + pr;
}

/* Index of the last column that (at least partly) fits when drawing from
 * left_col, given the gutter width. Always returns >= left_col. */
static int last_visible_col(App *app, int left_col, int gutter) {
    int x = gutter;
    int c = left_col;
    for (;;) {
        int cellw = col_cell_w(app, c);
        if (x + cellw > COLS && c > left_col) return c - 1;
        x += cellw + 1;                 /* +1 blank gap between columns */
        if (x >= COLS) return c;
        c++;
    }
}

/* Height (in screen lines) a sheet row needs, given visible columns. cell-padding
 * applies on all four sides, so the row is `pad` blank lines + the tallest cell's
 * wrapped content + `pad` blank lines. While a cell is being edited its content
 * height comes from the live edit buffer, so the row grows as you type. */
static int row_height(App *app, int r, int first_col, int last_col) {
    int pt = app->cfg.cell_padding[0];   /* top    */
    int pb = app->cfg.cell_padding[2];   /* bottom */
    int h = 1;
    for (int c = first_col; c <= last_col; c++) {
        int cw = col_content_w(app, c);
        Lines L = {0};
        if (app->mode == MODE_INSERT &&
            r == app->cur_row && c == app->cur_col) {
            wrap_text(app->edit.p ? app->edit.p : "", cw, -1, &L, NULL, NULL);
        } else {
            const char *t = sheet_get(app->sheet, r, c);
            if (!t[0]) continue;
            wrap_text(t, cw, -1, &L, NULL, NULL);
        }
        if (L.n > h) h = L.n;
        lines_free(&L);
    }
    return h + pt + pb;            /* top + bottom padding */
}

void ui_draw(App *app) {
    erase();

    int pt = app->cfg.cell_padding[0];   /* top    */
    int pr = app->cfg.cell_padding[1];   /* right  */
    int pb = app->cfg.cell_padding[2];   /* bottom */
    int pl = app->cfg.cell_padding[3];   /* left   */
    (void)pb;                            /* bottom is accounted for in row_height */

    /* Lines: 0 = column header, 1..usable_h = data rows, LINES-1 = status.
     * Data must stop at LINES-2 so neither a row nor the caret lands on the
     * status line. */
    int usable_h = LINES - 2;
    if (usable_h < 2) usable_h = 2;

    /* Gutter wide enough for the largest row number that can become visible.
     * Base this on cur_row (known now), NOT top_row: the vertical-scroll loop
     * below hasn't updated top_row yet, so on a big jump like `G` it still holds
     * the old (small) value and the gutter would be sized too narrow — wide row
     * numbers would then get a negative x and not draw until the next redraw.
     * Any visible row index is <= cur_row + usable_h (top_row settles <= cur_row). */
    int gutter = digits(app->cur_row + usable_h + 2);
    if (gutter < 3) gutter = 3;
    gutter += 1;                           /* trailing space */

    int want_y = -1, want_x = -1;          /* final hardware-cursor position */

    /* Horizontal scroll to keep the cursor column visible (widths vary). */
    if (app->cur_col < app->left_col) app->left_col = app->cur_col;
    while (app->left_col < app->cur_col &&
           last_visible_col(app, app->left_col, gutter) < app->cur_col)
        app->left_col++;
    int first_col = app->left_col;
    int last_col  = last_visible_col(app, first_col, gutter);

    /* Vertical scroll: advance top_row until the cursor row fits. */
    if (app->cur_row < app->top_row) app->top_row = app->cur_row;
    /* Fast path for large downward jumps (e.g. `G`): every row is >= 1 line
     * tall, so the cursor can't sit more than usable_h rows below the top.
     * Start the search there instead of stepping one row at a time. */
    if (app->cur_row - app->top_row > usable_h)
        app->top_row = app->cur_row - usable_h + 1;
    for (;;) {
        int y = 1, fits = 0;
        for (int r = app->top_row; r <= app->cur_row; r++) {
            int h = row_height(app, r, first_col, last_col);
            if (r == app->cur_row) { fits = (y + h - 1 <= usable_h); break; }
            y += h;
            if (y > usable_h) break;
        }
        if (fits || app->top_row >= app->cur_row) break;
        app->top_row++;
    }

    /* Header row (column letters). */
    attron(COLOR_PAIR(PAIR_HEADER));
    for (int i = 0; i < COLS; i++) mvaddch(0, i, ' ');
    char lbl[16];
    for (int c = first_col, x = gutter; c <= last_col; c++) {
        int cellw = col_cell_w(app, c);
        ui_col_label(c, lbl, sizeof(lbl));
        int off = (cellw - (int)strlen(lbl)) / 2;
        if (off < 0) off = 0;
        mvaddnstr(0, x + off, lbl, cellw - off);
        x += cellw + 1;
    }
    attroff(COLOR_PAIR(PAIR_HEADER));

    /* Data rows. Render down to the bottom of the viewport even past the
     * sheet's current extent, so the empty grid (row numbers + columns)
     * fills the terminal like a spreadsheet. */
    int y = 1;
    for (int r = app->top_row; y <= usable_h; r++) {
        int h = row_height(app, r, first_col, last_col);

        /* gutter: row number, right-aligned, on the row's first content line
         * (i.e. below the top padding) so it lines up with the cell text. */
        attron(COLOR_PAIR(PAIR_LINENUM));
        for (int i = 0; i < h && y + i <= usable_h; i++)
            for (int g = 0; g < gutter; g++) mvaddch(y + i, g, ' ');
        char num[16];
        snprintf(num, sizeof(num), "%d", r + 1);
        if (y + pt <= usable_h)
            mvaddstr(y + pt, gutter - 1 - (int)strlen(num), num);
        attroff(COLOR_PAIR(PAIR_LINENUM));

        for (int c = first_col, x = gutter; c <= last_col; c++) {
            int cw = col_content_w(app, c);
            int cellw = pl + cw + pr;
            int is_current = (r == app->cur_row && c == app->cur_col);
            int editing = is_current && app->mode == MODE_INSERT;

            /* Skip wrapping work for empty, non-editing cells (the common case
             * on a mostly-blank grid) — just paint the blank field. */
            const char *text = editing ? NULL : sheet_get(app->sheet, r, c);
            int blank = !editing && !text[0];

            Lines L = {0};
            int cl = 0, cc = 0;
            if (editing)
                wrap_text(app->edit.p ? app->edit.p : "", cw,
                          app->edit.cursor, &L, &cl, &cc);
            else if (!blank)
                wrap_text(text, cw, -1, &L, NULL, NULL);

            int pair = is_current ? PAIR_CURRENT : PAIR_CELL;
            attron(COLOR_PAIR(pair));
            if (is_current && app->cfg.hl_bold) attron(A_BOLD);
            for (int i = 0; i < h; i++) {
                int yy = y + i;
                if (yy > usable_h) break;
                /* paint the full cell field (left/right + top/bottom padding) */
                for (int k = 0; k < cellw; k++) mvaddch(yy, x + k, ' ');
                int li = i - pt;             /* text line index (top padding) */
                if (li >= 0 && li < L.n)
                    mvaddnstr(yy, x + pl, L.v[li], -1); /* whole (multi-byte) line */
            }
            if (is_current && app->cfg.hl_bold) attroff(A_BOLD);
            attroff(COLOR_PAIR(pair));

            if (is_current) {
                if (editing) { want_y = y + pt + cl; want_x = x + pl + cc; }
                else         { want_y = y + pt;      want_x = x + pl; }
            }
            if (!blank) lines_free(&L);

            /* column separator in the 1-col gap after this cell field */
            if (app->cfg.sep_show && c < last_col) {
                attron(COLOR_PAIR(PAIR_SEP));
                for (int i = 0; i < h && y + i <= usable_h; i++)
                    mvaddstr(y + i, x + cellw, app->cfg.sep_char);
                attroff(COLOR_PAIR(PAIR_SEP));
            }
            x += cellw + 1;
        }
        y += h;
    }

    /* ---- status line ---- */
    int sy = LINES - 1;
    attron(COLOR_PAIR(PAIR_STATUS));
    for (int i = 0; i < COLS; i++) mvaddch(sy, i, ' ');

    if (app->mode == MODE_COMMAND || app->mode == MODE_SEARCH) {
        mvaddnstr(sy, 0, app->cmd.p ? app->cmd.p : ":", COLS - 1);
        want_y = sy; want_x = app->cmd.cursor;
    } else {
        const char *modes = app->mode == MODE_INSERT ? " -- INSERT -- "
                                                      : " NORMAL ";
        char left[512];
        const char *fname = app->sheet->filename ? app->sheet->filename
                                                  : "[no name]";
        if (app->status[0])
            snprintf(left, sizeof(left), "%s %s", modes, app->status);
        else
            snprintf(left, sizeof(left), "%s %s%s", modes, fname,
                     app->sheet->dirty ? " [+]" : "");
        mvaddnstr(sy, 0, left, COLS - 1);

        char addr[32];
        ui_col_label(app->cur_col, lbl, sizeof(lbl));
        snprintf(addr, sizeof(addr), "%s%d  ", lbl, app->cur_row + 1);
        int ax = COLS - (int)strlen(addr);
        if (ax > 0) mvaddstr(sy, ax, addr);
    }
    attroff(COLOR_PAIR(PAIR_STATUS));

    /* Visible caret in every mode: on the active cell (NORMAL), at the edit
     * position (INSERT), or on the command line (COMMAND). */
    curs_set(1);
    if (want_x >= 0 && want_y >= 0 && want_y < LINES && want_x < COLS)
        move(want_y, want_x);

    refresh();
}
