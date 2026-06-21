/* io_csv.c — RFC4180-ish CSV reader/writer with multi-line quoted fields.
 * SPDX-License-Identifier: MIT */
#include "io.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Growable byte buffer. */
typedef struct { char *p; size_t len, cap; } Buf;

static int buf_push(Buf *b, char c) {
    if (b->len + 1 >= b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 64;
        char *np = realloc(b->p, nc);
        if (!np) return -1;
        b->p = np; b->cap = nc;
    }
    b->p[b->len++] = c;
    return 0;
}

Sheet *csv_load(const char *path, const char **errmsg) {
    FILE *f = fopen(path, "rb");
    if (!f) { if (errmsg) *errmsg = "cannot open file"; return NULL; }

    Sheet *s = sheet_new(1, 1);
    if (!s) { fclose(f); if (errmsg) *errmsg = "out of memory"; return NULL; }

    Buf field = {0};
    int row = 0, col = 0;
    int in_quotes = 0;
    int field_started = 0; /* whether the current row/field has any data yet */
    int c;

    while ((c = fgetc(f)) != EOF) {
        if (in_quotes) {
            if (c == '"') {
                int n = fgetc(f);
                if (n == '"') { buf_push(&field, '"'); }     /* escaped quote */
                else { in_quotes = 0; if (n != EOF) ungetc(n, f); }
            } else {
                buf_push(&field, (char)c);
            }
            continue;
        }
        switch (c) {
        case '"':
            in_quotes = 1; field_started = 1;
            break;
        case ',':
            buf_push(&field, '\0');
            sheet_set(s, row, col, field.p ? field.p : "");
            field.len = 0;
            col++; field_started = 1;
            break;
        case '\r':
            break; /* swallow; '\n' ends the row */
        case '\n':
            buf_push(&field, '\0');
            if (col > 0 || field_started || (field.len > 1))
                sheet_set(s, row, col, field.p ? field.p : "");
            field.len = 0;
            row++; col = 0; field_started = 0;
            break;
        default:
            buf_push(&field, (char)c);
            field_started = 1;
            break;
        }
    }
    /* flush trailing field/row if file did not end with newline */
    if (field.len > 0 || field_started || col > 0) {
        buf_push(&field, '\0');
        sheet_set(s, row, col, field.p ? field.p : "");
    }

    free(field.p);
    fclose(f);
    s->dirty = 0;          /* a freshly loaded sheet is clean */
    return s;
}

static int needs_quote(const char *t) {
    for (const char *p = t; *p; p++)
        if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r')
            return 1;
    return 0;
}

int csv_save(const Sheet *s, const char *path, const char **errmsg) {
    FILE *f = fopen(path, "wb");
    if (!f) { if (errmsg) *errmsg = "cannot open file for writing"; return -1; }

    /* Determine the used extent so we don't emit a sea of trailing commas.
     * (CSV is a dense format: empty interior cells still need their commas.) */
    int max_row = 0, max_col = 0;
    sheet_extent(s, &max_row, &max_col);

    for (int r = 0; r < max_row; r++) {
        for (int c = 0; c < max_col; c++) {
            const char *t = sheet_get(s, r, c);
            if (needs_quote(t)) {
                fputc('"', f);
                for (const char *p = t; *p; p++) {
                    if (*p == '"') fputc('"', f);
                    fputc(*p, f);
                }
                fputc('"', f);
            } else {
                fputs(t, f);
            }
            if (c + 1 < max_col) fputc(',', f);
        }
        fputc('\n', f);
    }

    fclose(f);
    return 0;
}
