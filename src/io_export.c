/* io_export.c — JSON (triplet) and HTML export, plus the headless inspectors
 * used by the CLI flags. Self-contained: no ncurses / UI dependency so it can
 * run from a non-interactive command and be unit-tested cheaply.
 * SPDX-License-Identifier: MIT */
#include "io.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Spreadsheet-style column label: 0->A, 25->Z, 26->AA, ... (bijective base 26).
 * Kept local so this module needn't pull in ui.c. */
static void col_label(int col, char *buf, size_t bufsz) {
    char tmp[16];
    int n = 0;
    col += 1;
    while (col > 0 && n < (int)sizeof(tmp)) {
        int rem = (col - 1) % 26;
        tmp[n++] = (char)('A' + rem);
        col = (col - 1) / 26;
    }
    size_t j = 0;
    while (n > 0 && j + 1 < bufsz) buf[j++] = tmp[--n];
    buf[j] = '\0';
}

/* ---- JSON ---------------------------------------------------------- */

static void put_json_str(FILE *f, const char *s) {
    fputc('"', f);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        switch (c) {
        case '"':  fputs("\\\"", f); break;
        case '\\': fputs("\\\\", f); break;
        case '\n': fputs("\\n", f);  break;
        case '\r': fputs("\\r", f);  break;
        case '\t': fputs("\\t", f);  break;
        default:
            if (c < 0x20) fprintf(f, "\\u%04x", c);  /* other control bytes */
            else          fputc(c, f);               /* UTF-8 passes through */
        }
    }
    fputc('"', f);
}

/* [[1,"A","foo"],[1000,"HHZ","bar"]] — every non-empty cell, row-major. */
void export_cells_json(const Sheet *s, FILE *f) {
    int n = 0;
    CellRef *cells = sheet_cells_sorted(s, &n);
    char lbl[16];
    fputc('[', f);
    for (int i = 0; i < n; i++) {
        if (i) fputc(',', f);
        col_label(cells[i].col, lbl, sizeof(lbl));
        fprintf(f, "[%d,", cells[i].row + 1);
        put_json_str(f, lbl);
        fputc(',', f);
        put_json_str(f, cells[i].text);
        fputc(']', f);
    }
    fputs("]\n", f);
    free(cells);
}

static int int_cmp(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

/* ["A","C","HHZ"] — distinct columns that contain any data, ascending. */
void export_columns_json(const Sheet *s, FILE *f) {
    int n = 0;
    CellRef *cells = sheet_cells_sorted(s, &n);
    int *cols = n ? malloc((size_t)n * sizeof(int)) : NULL;
    for (int i = 0; i < n; i++) cols[i] = cells[i].col;
    if (cols) qsort(cols, (size_t)n, sizeof(int), int_cmp);
    char lbl[16];
    int first = 1, prev = -1;
    fputc('[', f);
    for (int i = 0; i < n; i++) {
        if (cols[i] == prev) continue;          /* dedupe */
        if (!first) fputc(',', f);
        first = 0;
        col_label(cols[i], lbl, sizeof(lbl));
        put_json_str(f, lbl);
        prev = cols[i];
    }
    fputs("]\n", f);
    free(cols);
    free(cells);
}

/* [1,3,1000] — distinct 1-based rows that contain any data, ascending. */
void export_lines_json(const Sheet *s, FILE *f) {
    int n = 0;
    CellRef *cells = sheet_cells_sorted(s, &n);   /* already row-major */
    int first = 1, prev = -1;
    fputc('[', f);
    for (int i = 0; i < n; i++) {
        if (cells[i].row == prev) continue;      /* dedupe adjacent */
        if (!first) fputc(',', f);
        first = 0;
        fprintf(f, "%d", cells[i].row + 1);
        prev = cells[i].row;
    }
    fputs("]\n", f);
    free(cells);
}

int export_json(const Sheet *s, const char *path, const char **errmsg) {
    FILE *f = fopen(path, "wb");
    if (!f) { if (errmsg) *errmsg = "cannot open for writing"; return -1; }
    export_cells_json(s, f);
    int err = ferror(f);
    fclose(f);
    if (err) { if (errmsg) *errmsg = "write error"; return -1; }
    return 0;
}

/* ---- HTML ---------------------------------------------------------- */

static void put_html(FILE *f, const char *s) {
    for (; *s; s++) {
        switch (*s) {
        case '&':  fputs("&amp;", f);  break;
        case '<':  fputs("&lt;", f);   break;
        case '>':  fputs("&gt;", f);   break;
        case '\n': fputs("<br>", f);   break;
        default:   fputc(*s, f);       break;
        }
    }
}

int export_html(const Sheet *s, const char *path, const char **errmsg) {
    FILE *f = fopen(path, "wb");
    if (!f) { if (errmsg) *errmsg = "cannot open for writing"; return -1; }

    int rows, cols;
    sheet_extent(s, &rows, &cols);

    fputs("<!DOCTYPE html>\n<html>\n<head>\n<meta charset=\"utf-8\">\n<title>",
          f);
    put_html(f, s->sheet_name ? s->sheet_name : "table-notes");
    fputs("</title>\n</head>\n<body>\n"
          "<table border=\"1\" cellspacing=\"0\" cellpadding=\"4\">\n", f);
    for (int r = 0; r < rows; r++) {
        fputs("  <tr>", f);
        for (int c = 0; c < cols; c++) {
            fputs("<td>", f);
            put_html(f, sheet_get(s, r, c));
            fputs("</td>", f);
        }
        fputs("</tr>\n", f);
    }
    fputs("</table>\n</body>\n</html>\n", f);

    int err = ferror(f);
    fclose(f);
    if (err) { if (errmsg) *errmsg = "write error"; return -1; }
    return 0;
}
