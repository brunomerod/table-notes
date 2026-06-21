/* main.c — Table Notes entry point.
 * SPDX-License-Identifier: MIT */
#include "app.h"
#include "config.h"
#include "io.h"
#include "ui.h"
#include "input.h"

#include <locale.h>
#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char *prog) {
    fprintf(stderr,
        "Table Notes — terminal table note-taking (no formulas)\n"
        "usage: %s [-a|--at <cell>] [file.ods | file.csv]\n"
        "  -a, --at <cell>          open with the cursor at an A1-style cell (e.g. B3)\n"
        "\n"
        "headless (no UI; print triplet JSON to stdout):\n"
        "  -ne,  --non-empty-cells   <file>   [[1,\"A\",\"foo\"],[1000,\"HHZ\",\"bar\"]]\n"
        "  -nec, --non-empty-columns <file>   [\"A\",\"HHZ\"]\n"
        "  -nel, --non-empty-lines   <file>   [1,1000]\n"
        "  -i,   --insert <cell> <text> <file>  set a cell and save the file\n",
        prog);
}

/* Headless inspectors: load and print, no UI. Returns the process exit code. */
static int run_inspect(const char *what, const char *path) {
    if (!path) { fprintf(stderr, "error: %s needs a file argument\n", what); return 2; }
    const char *err = NULL;
    Sheet *s = io_load(path, &err);
    if (!s) { fprintf(stderr, "error: cannot read %s: %s\n", path, err ? err : "?"); return 1; }
    if (!strcmp(what, "cells"))        export_cells_json(s, stdout);
    else if (!strcmp(what, "columns")) export_columns_json(s, stdout);
    else                               export_lines_json(s, stdout);
    sheet_free(s);
    return 0;
}

/* Headless insert: set <cell>=<text> in <path> and save it (creating it if
 * absent). Returns the process exit code. */
static int run_insert(const char *cell, const char *text, const char *path) {
    if (!path) { fprintf(stderr, "error: -i needs a target file\n"); return 2; }
    int r, c;
    if (ui_parse_cell(cell, &r, &c) != 0) {
        fprintf(stderr, "error: bad cell '%s' (expected e.g. B1)\n", cell);
        return 2;
    }
    const char *err = NULL;
    Sheet *s = io_load(path, &err);     /* missing/unreadable file -> fresh sheet */
    if (!s) s = sheet_new(1, 1);
    if (!s) { fprintf(stderr, "out of memory\n"); return 1; }
    sheet_set(s, r, c, text);
    int rc = io_save(s, path, &err);
    if (rc != 0) fprintf(stderr, "error: save failed: %s\n", err ? err : "?");
    sheet_free(s);
    return rc == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
    setlocale(LC_ALL, "");

    const char *path = NULL;
    const char *at = NULL;
    const char *inspect = NULL;          /* "cells" / "columns" / "lines" */
    const char *ins_cell = NULL, *ins_text = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
            usage(argv[0]);
            return 0;
        } else if (!strcmp(a, "-a") || !strcmp(a, "--at")) {
            if (i + 1 < argc) at = argv[++i];
            else { usage(argv[0]); return 2; }
        } else if (!strncmp(a, "--at=", 5)) {
            at = a + 5;
        } else if (!strncmp(a, "-a", 2) && a[2]) {
            at = a + 2;                  /* -aB3 */
        } else if (!strcmp(a, "-ne")  || !strcmp(a, "--non-empty-cells")) {
            inspect = "cells";
        } else if (!strcmp(a, "-nec") || !strcmp(a, "--non-empty-columns")) {
            inspect = "columns";
        } else if (!strcmp(a, "-nel") || !strcmp(a, "--non-empty-lines")) {
            inspect = "lines";
        } else if (!strcmp(a, "-i") || !strcmp(a, "--insert")) {
            if (i + 2 < argc) { ins_cell = argv[++i]; ins_text = argv[++i]; }
            else { usage(argv[0]); return 2; }
        } else {
            path = a;
        }
    }

    /* Headless modes run without ncurses and exit immediately. */
    if (inspect)  return run_inspect(inspect, path);
    if (ins_cell) return run_insert(ins_cell, ins_text, path);

    App app;
    memset(&app, 0, sizeof(app));
    config_load(&app.cfg);

    const char *load_err = NULL;
    if (path) {
        app.sheet = io_load(path, &load_err);
        if (app.sheet) {
            sheet_set_filename(app.sheet, path);
        } else {
            app.sheet = sheet_new(1, 1);
            sheet_set_filename(app.sheet, path);
            snprintf(app.status, sizeof(app.status),
                     "new file (%s: %s)", path,
                     load_err ? load_err : "could not read");
        }
    } else {
        app.sheet = sheet_new(1, 1);
    }
    if (!app.sheet) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }
    app.sheet->dirty = 0;

    /* Optional --at <cell>: position the cursor on open. */
    if (at) {
        int r, c;
        if (ui_parse_cell(at, &r, &c) == 0) {
            sheet_ensure(app.sheet, r + 1, c + 1);
            app.cur_row = r;
            app.cur_col = c;
        } else {
            snprintf(app.status, sizeof(app.status),
                     "ignored --at '%s' (expected a cell like B3)", at);
        }
    }

    ui_init(&app.cfg);

    while (!app.quit) {
        ui_draw(&app);
        int ch = getch();
        if (ch == ERR) continue;
        input_handle(&app, ch);
    }

    ui_teardown();

    editbuf_free(&app.edit);
    editbuf_free(&app.cmd);
    undo_free(&app.undo);
    free(app.yank);
    sheet_free(app.sheet);
    return 0;
}
