/* input.c — modal key handling (NORMAL / INSERT / COMMAND).
 * SPDX-License-Identifier: MIT */
#include "input.h"
#include "io.h"
#include "ui.h"

#include <ncurses.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static void set_status(App *app, const char *msg) {
    snprintf(app->status, sizeof(app->status), "%s", msg ? msg : "");
}

/* Largest row/col index (0-based) that holds content, +1 (i.e. extent). */
static void used_extent(const Sheet *s, int *rows, int *cols) {
    sheet_extent(s, rows, cols);
}

/* ---- movement ----------------------------------------------------- */

static void move_to(App *app, int r, int c) {
    if (r < 0) r = 0;
    if (c < 0) c = 0;
    sheet_ensure(app->sheet, r + 1, c + 1);  /* allow navigating into blanks */
    app->cur_row = r;
    app->cur_col = c;
}

/* Set a cell and record the change for undo. A no-op change records nothing. */
static void set_cell(App *app, int r, int c, const char *text) {
    const char *nw = text ? text : "";
    const char *cur = sheet_get(app->sheet, r, c);
    if (!strcmp(cur, nw)) return;
    undo_push(&app->undo, r, c, cur, nw);   /* dups cur before sheet_set frees it */
    sheet_set(app->sheet, r, c, nw);
}

/* ---- editing ------------------------------------------------------ */

static void begin_insert(App *app) {
    editbuf_set(&app->edit, sheet_get(app->sheet, app->cur_row, app->cur_col));
    app->mode = MODE_INSERT;
    set_status(app, "");
}

static void commit_insert(App *app) {
    set_cell(app, app->cur_row, app->cur_col,
             app->edit.p ? app->edit.p : "");
    editbuf_clear(&app->edit);
    app->mode = MODE_NORMAL;
}

/* ---- undo / redo, yank / paste, search ---------------------------- */

static void do_undo(App *app) {
    int r, c; const char *t;
    if (undo_undo(&app->undo, &r, &c, &t)) {
        sheet_set(app->sheet, r, c, t);     /* apply without re-recording */
        move_to(app, r, c);
        set_status(app, "undo");
    } else {
        set_status(app, "already at oldest change");
    }
}

static void do_redo(App *app) {
    int r, c; const char *t;
    if (undo_redo(&app->undo, &r, &c, &t)) {
        sheet_set(app->sheet, r, c, t);
        move_to(app, r, c);
        set_status(app, "redo");
    } else {
        set_status(app, "already at newest change");
    }
}

static void do_yank(App *app) {
    const char *t = sheet_get(app->sheet, app->cur_row, app->cur_col);
    char *copy = malloc(strlen(t) + 1);
    if (!copy) return;
    strcpy(copy, t);
    free(app->yank);
    app->yank = copy;
    set_status(app, "yanked cell");
}

static void do_cut(App *app) {
    do_yank(app);
    set_cell(app, app->cur_row, app->cur_col, "");
    set_status(app, "cut cell");
}

static void do_paste(App *app) {
    if (!app->yank) { set_status(app, "register empty"); return; }
    set_cell(app, app->cur_row, app->cur_col, app->yank);
    set_status(app, "pasted");
}

/* Find the next/previous cell whose text contains app->search, scanning the
 * populated cells in row-major order from the current cell and wrapping around.
 * dir = +1 (forward) / -1 (backward). Only non-empty cells can match. */
static int find_match(App *app, int dir) {
    if (!app->search[0]) return 0;
    int n = 0;
    CellRef *cells = sheet_cells_sorted(app->sheet, &n);
    if (n == 0) return 0;
    int cr = app->cur_row, cc = app->cur_col;
    int best = -1, wrap = -1;

    if (dir >= 0) {                              /* first match after cursor */
        for (int i = 0; i < n; i++) {
            if (!strstr(cells[i].text, app->search)) continue;
            if (wrap < 0) wrap = i;              /* lowest match (wrap target) */
            if (cells[i].row > cr ||
                (cells[i].row == cr && cells[i].col > cc)) { best = i; break; }
        }
    } else {                                     /* last match before cursor */
        for (int i = n - 1; i >= 0; i--) {
            if (!strstr(cells[i].text, app->search)) continue;
            if (wrap < 0) wrap = i;              /* highest match (wrap target) */
            if (cells[i].row < cr ||
                (cells[i].row == cr && cells[i].col < cc)) { best = i; break; }
        }
    }
    if (best < 0) best = wrap;                   /* none past cursor: wrap */

    int found = 0;
    if (best >= 0) { move_to(app, cells[best].row, cells[best].col); found = 1; }
    free(cells);
    return found;
}

/* ---- command execution ------------------------------------------- */

static char *str_trim(char *s) {
    while (*s == ' ') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\n')) *--e = '\0';
    return s;
}

/* Reject file names that contain control bytes or are not valid UTF-8 — these
 * are almost always stray/garbage input, never something the user typed on
 * purpose, and writing them creates binary-named files on disk. */
static int filename_is_safe(const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        unsigned char c = *p;
        if (c < 0x20 || c == 0x7F) return 0;       /* control byte */
        int n;
        if (c < 0x80)                    n = 0;     /* ASCII */
        else if (c >= 0xC2 && c <= 0xDF) n = 1;     /* 2-byte lead */
        else if (c >= 0xE0 && c <= 0xEF) n = 2;     /* 3-byte lead */
        else if (c >= 0xF0 && c <= 0xF4) n = 3;     /* 4-byte lead */
        else return 0;                              /* lone continuation / bad lead */
        p++;
        for (int i = 0; i < n; i++) {
            if ((*p & 0xC0) != 0x80) return 0;      /* missing continuation byte */
            p++;
        }
    }
    return 1;
}

static int ends_with(const char *s, const char *suffix) {
    size_t a = strlen(s), b = strlen(suffix);
    return a >= b && strcasecmp(s + a - b, suffix) == 0;
}

static void do_save(App *app, const char *arg) {
    const char *target = (arg && arg[0]) ? arg : app->sheet->filename;
    if (!target) { set_status(app, "E: no file name (use :w <file>)"); return; }
    if (!filename_is_safe(target)) {
        set_status(app, "E: refusing to write file with invalid name");
        return;
    }
    const char *err = NULL;
    if (io_save(app->sheet, target, &err) == 0) {
        /* Only adopt a new name when one was given; for a bare `:w`, target
         * already IS sheet->filename (don't free the buffer we're holding). */
        if (target != app->sheet->filename)
            sheet_set_filename(app->sheet, target);
        app->sheet->dirty = 0;
        char m[300];
        snprintf(m, sizeof(m), "wrote %s",
                 app->sheet->filename ? app->sheet->filename : "");
        set_status(app, m);
    } else {
        char m[300];
        snprintf(m, sizeof(m), "E: save failed: %s", err ? err : "unknown");
        set_status(app, m);
    }
}

static void do_edit(App *app, const char *arg) {
    if (!arg || !arg[0]) { set_status(app, "E: :e needs a file name"); return; }
    if (!filename_is_safe(arg)) { set_status(app, "E: invalid file name"); return; }
    if (app->sheet->dirty) { set_status(app, "E: unsaved changes (:e! to discard)"); return; }
    const char *err = NULL;
    Sheet *ns = io_load(arg, &err);
    if (!ns) {
        char m[300];
        snprintf(m, sizeof(m), "E: open failed: %s", err ? err : "unknown");
        set_status(app, m);
        return;
    }
    sheet_set_filename(ns, arg);
    sheet_free(app->sheet);
    app->sheet = ns;
    app->cur_row = app->cur_col = app->top_row = app->left_col = 0;
    char m[300];
    snprintf(m, sizeof(m), "opened %s", arg);
    set_status(app, m);
}

/* :export <file> — write a lossy JSON (triplet) or HTML view, chosen by the
 * file extension. Does NOT change the working file name or the dirty flag. */
static void do_export(App *app, const char *arg) {
    if (!arg || !arg[0]) { set_status(app, "E: :export needs a file name"); return; }
    if (!filename_is_safe(arg)) { set_status(app, "E: invalid file name"); return; }
    const char *err = NULL, *kind;
    int rc;
    if (ends_with(arg, ".json")) {
        rc = export_json(app->sheet, arg, &err); kind = "json";
    } else if (ends_with(arg, ".html") || ends_with(arg, ".htm")) {
        rc = export_html(app->sheet, arg, &err); kind = "html";
    } else {
        set_status(app, "E: export target must end in .json or .html");
        return;
    }
    char m[300];
    if (rc == 0) snprintf(m, sizeof(m), "exported %s (%s)", arg, kind);
    else         snprintf(m, sizeof(m), "E: export failed: %s", err ? err : "?");
    set_status(app, m);
}

static void run_command(App *app) {
    /* cmd.p starts with ':' */
    char buf[512];
    snprintf(buf, sizeof(buf), "%s", app->cmd.p ? app->cmd.p + 1 : "");
    char *cmd = str_trim(buf);

    /* split first token / remainder */
    char *sp = strchr(cmd, ' ');
    char *arg = NULL;
    if (sp) { *sp = '\0'; arg = str_trim(sp + 1); }

    if (!strcmp(cmd, "w"))                       do_save(app, arg);
    else if (!strcmp(cmd, "q")) {
        if (app->sheet->dirty) set_status(app, "E: unsaved changes (:q! to discard)");
        else app->quit = 1;
    }
    else if (!strcmp(cmd, "q!"))                 app->quit = 1;
    else if (!strcmp(cmd, "wq") || !strcmp(cmd, "x")) {
        do_save(app, arg);
        if (!app->sheet->dirty) app->quit = 1;
    }
    else if (!strcmp(cmd, "e"))                  do_edit(app, arg);
    else if (!strcmp(cmd, "e!")) { app->sheet->dirty = 0; do_edit(app, arg); }
    else if (!strcmp(cmd, "export"))             do_export(app, arg);
    else if (cmd[0] == '\0')                     ; /* bare ":" — no-op */
    else {
        char m[300];
        snprintf(m, sizeof(m), "E: unknown command: %s", cmd);
        set_status(app, m);
    }

    editbuf_clear(&app->cmd);
    if (!app->quit) app->mode = MODE_NORMAL;
}

/* ---- mode handlers ------------------------------------------------ */

static void adjust_col_width(App *app, int step) {
    /* Resize only the current column (per-column override). */
    int w = sheet_col_width(app->sheet, app->cur_col);
    if (w <= 0) w = app->cfg.col_width;        /* start from the default */
    w += step;
    if (w < 3)   w = 3;
    if (w > 200) w = 200;
    sheet_set_col_width(app->sheet, app->cur_col, w);
    char lbl[16];
    ui_col_label(app->cur_col, lbl, sizeof(lbl));
    char m[64];
    snprintf(m, sizeof(m), "column %s width: %d", lbl, w);
    set_status(app, m);
}

/* Run a logical NORMAL-mode action (resolved from the configurable keymap). */
static void do_action(App *app, Action a) {
    int rows, cols;
    switch (a) {
    case ACT_LEFT:   move_to(app, app->cur_row, app->cur_col - 1); break;
    case ACT_RIGHT:  move_to(app, app->cur_row, app->cur_col + 1); break;
    case ACT_UP:     move_to(app, app->cur_row - 1, app->cur_col); break;
    case ACT_DOWN:   move_to(app, app->cur_row + 1, app->cur_col); break;
    case ACT_ROW_START: move_to(app, app->cur_row, 0); break;
    case ACT_ROW_END:
        used_extent(app->sheet, &rows, &cols);
        move_to(app, app->cur_row, cols > 0 ? cols - 1 : 0);
        break;
    case ACT_GOTO_TOP:    move_to(app, 0, app->cur_col); break;
    case ACT_GOTO_BOTTOM:
        used_extent(app->sheet, &rows, &cols);
        move_to(app, rows > 0 ? rows - 1 : 0, app->cur_col);
        break;
    case ACT_EDIT:   begin_insert(app); break;
    case ACT_CLEAR:  sheet_set(app->sheet, app->cur_row, app->cur_col, ""); break;
    case ACT_COL_WIDER:    adjust_col_width(app, +2); break;
    case ACT_COL_NARROWER: adjust_col_width(app, -2); break;
    case ACT_COMMAND:
        app->mode = MODE_COMMAND;
        editbuf_set(&app->cmd, ":");
        set_status(app, "");
        break;
    case ACT_UNDO:   do_undo(app); break;
    case ACT_REDO:   do_redo(app); break;
    case ACT_PASTE:  do_paste(app); break;
    case ACT_SEARCH:
        app->mode = MODE_SEARCH;
        editbuf_set(&app->cmd, "/");
        set_status(app, "");
        break;
    case ACT_SEARCH_NEXT:
        if (!find_match(app, +1)) set_status(app, "pattern not found");
        break;
    case ACT_SEARCH_PREV:
        if (!find_match(app, -1)) set_status(app, "pattern not found");
        break;
    default: break;
    }
}

static void handle_normal(App *app, int ch) {
    /* multi-key prefixes (fixed): gg -> top, dd -> clear */
    if (app->pending_g) {
        app->pending_g = 0;
        if (ch == 'g') { do_action(app, ACT_GOTO_TOP); return; }
    }
    if (app->pending_d) {
        app->pending_d = 0;
        if (ch == 'd') { do_cut(app); return; }   /* dd = cut (yank + clear) */
    }
    if (app->pending_y) {
        app->pending_y = 0;
        if (ch == 'y') { do_yank(app); return; }   /* yy = yank cell */
    }
    if (ch == 'g') { app->pending_g = 1; return; }
    if (ch == 'd') { app->pending_d = 1; return; }
    if (ch == 'y') { app->pending_y = 1; return; }

    /* Normalise Enter variants to a single key for keymap lookup. */
    int key = (ch == '\n' || ch == KEY_ENTER) ? '\r' : ch;

    Action a = keymap_lookup(&app->cfg.keymap, key);
    if (a != ACT_NONE) do_action(app, a);
}

static void handle_insert(App *app, int ch) {
    switch (ch) {
    case 27: { /* ESC, or the ESC-prefix of Alt+Enter */
        nodelay(stdscr, TRUE);
        int n = getch();
        nodelay(stdscr, FALSE);
        if (n == '\n' || n == '\r' || n == KEY_ENTER) {
            editbuf_insert(&app->edit, "\n");   /* Alt+Enter: newline in cell */
        } else {
            commit_insert(app);                 /* plain ESC: leave INSERT */
            if (n != ERR) input_handle(app, n); /* don't drop the next key */
        }
        break;
    }
    case '\n': case '\r': case KEY_ENTER: {
        /* Calc-style: commit the cell, drop to the row below, and KEEP editing
         * (stay in INSERT on the new cell) for fast down-the-column entry. */
        int pending = ERR;
        if (ch == '\r') {               /* swallow a paired LF on CRLF terminals */
            nodelay(stdscr, TRUE);
            int n = getch();
            nodelay(stdscr, FALSE);
            if (n != '\n') pending = n; /* not a CRLF pair: handle it afterwards */
        }
        commit_insert(app);
        move_to(app, app->cur_row + 1, app->cur_col);
        begin_insert(app);              /* continue editing the cell below */
        if (pending != ERR) input_handle(app, pending);
        break;
    }
    case KEY_BACKSPACE: case 127: case 8:
        editbuf_backspace(&app->edit);
        break;
    case 23:   /* Ctrl-w: delete the word before the cursor (vim insert) */
        editbuf_delete_word(&app->edit);
        break;
    case KEY_DC:
        editbuf_delete(&app->edit);
        break;
    case KEY_LEFT:
        if (app->edit.cursor > 0) {
            app->edit.cursor--;
            while (app->edit.cursor > 0 &&
                   ((unsigned char)app->edit.p[app->edit.cursor] & 0xC0) == 0x80)
                app->edit.cursor--;
        }
        break;
    case KEY_RIGHT:
        if (app->edit.cursor < app->edit.len) {
            app->edit.cursor++;
            while (app->edit.cursor < app->edit.len &&
                   ((unsigned char)app->edit.p[app->edit.cursor] & 0xC0) == 0x80)
                app->edit.cursor++;
        }
        break;
    default:
        if (ch >= 32 && ch < 256 && ch != 127) {
            char s[2] = { (char)ch, '\0' };
            editbuf_insert(&app->edit, s);
        }
        break;
    }
}

static void handle_command(App *app, int ch) {
    switch (ch) {
    case 27: /* ESC */
        editbuf_clear(&app->cmd);
        app->mode = MODE_NORMAL;
        break;
    case '\n': case '\r': case KEY_ENTER:
        run_command(app);
        break;
    case KEY_BACKSPACE: case 127: case 8:
        if (app->cmd.len <= 1) { /* deleting the ':' cancels */
            editbuf_clear(&app->cmd);
            app->mode = MODE_NORMAL;
        } else {
            editbuf_backspace(&app->cmd);
        }
        break;
    default:
        if (ch >= 32 && ch < 256 && ch != 127) {
            char s[2] = { (char)ch, '\0' };
            editbuf_insert(&app->cmd, s);
        }
        break;
    }
}

/* Search input line: like the command line, but on Enter it runs a search
 * instead of a command. The buffer holds the leading '/'. */
static void handle_search(App *app, int ch) {
    switch (ch) {
    case 27: /* ESC cancels */
        editbuf_clear(&app->cmd);
        app->mode = MODE_NORMAL;
        break;
    case '\n': case '\r': case KEY_ENTER: {
        const char *pat = app->cmd.p ? app->cmd.p + 1 : "";
        snprintf(app->search, sizeof(app->search), "%s", pat);
        editbuf_clear(&app->cmd);
        app->mode = MODE_NORMAL;
        if (app->search[0] && !find_match(app, +1))
            set_status(app, "pattern not found");
        break;
    }
    case KEY_BACKSPACE: case 127: case 8:
        if (app->cmd.len <= 1) {            /* deleting the '/' cancels */
            editbuf_clear(&app->cmd);
            app->mode = MODE_NORMAL;
        } else {
            editbuf_backspace(&app->cmd);
        }
        break;
    default:
        if (ch >= 32 && ch < 256 && ch != 127) {
            char s[2] = { (char)ch, '\0' };
            editbuf_insert(&app->cmd, s);
        }
        break;
    }
}

void input_handle(App *app, int ch) {
    /* Any keypress clears a transient status (except while it's being set). */
    if (app->mode == MODE_NORMAL && ch != ':') app->status[0] = '\0';

    switch (app->mode) {
    case MODE_NORMAL:  handle_normal(app, ch);  break;
    case MODE_INSERT:  handle_insert(app, ch);  break;
    case MODE_COMMAND: handle_command(app, ch); break;
    case MODE_SEARCH:  handle_search(app, ch);  break;
    }
}
