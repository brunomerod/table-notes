/* test_io.c — non-interactive smoke test for the model + I/O backends.
 * SPDX-License-Identifier: MIT */
#include "../src/model.h"
#include "../src/io.h"
#include "../src/undo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } \
    else         { printf("ok  : %s\n", msg); } } while (0)

int main(void) {
    /* Build a sheet with a multi-line cell, a comma, and a quote. */
    Sheet *s = sheet_new(1, 1);
    sheet_set(s, 0, 0, "hello");
    sheet_set(s, 0, 1, "a,b \"q\"");
    sheet_set(s, 1, 0, "line1\nline2\nline3");
    sheet_set(s, 2, 2, "corner");
    sheet_set_sheet_name(s, "Notes");

    const char *err = NULL;

    /* CSV round-trip */
    CHECK(csv_save(s, "/tmp/tn_test.csv", &err) == 0, "csv_save");
    Sheet *c = csv_load("/tmp/tn_test.csv", &err);
    CHECK(c != NULL, "csv_load");
    CHECK(c && strcmp(sheet_get(c, 0, 0), "hello") == 0, "csv cell A1");
    CHECK(c && strcmp(sheet_get(c, 0, 1), "a,b \"q\"") == 0, "csv quoted cell B1");
    CHECK(c && strcmp(sheet_get(c, 1, 0), "line1\nline2\nline3") == 0,
          "csv multi-line A2");
    CHECK(c && strcmp(sheet_get(c, 2, 2), "corner") == 0, "csv cell C3");

    /* ODS round-trip (our STORED writer + reader) */
    CHECK(ods_save(s, "/tmp/tn_test.ods", &err) == 0, "ods_save");
    Sheet *o = ods_load("/tmp/tn_test.ods", &err);
    CHECK(o != NULL, "ods_load");
    CHECK(o && strcmp(sheet_get(o, 0, 0), "hello") == 0, "ods cell A1");
    CHECK(o && strcmp(sheet_get(o, 0, 1), "a,b \"q\"") == 0, "ods cell B1 escaping");
    CHECK(o && strcmp(sheet_get(o, 1, 0), "line1\nline2\nline3") == 0,
          "ods multi-line A2 (<text:p> split)");
    CHECK(o && strcmp(sheet_get(o, 2, 2), "corner") == 0, "ods cell C3");
    CHECK(o && o->sheet_name && strcmp(o->sheet_name, "Notes") == 0,
          "ods sheet name preserved");

    /* Per-column width persistence through ODS */
    Sheet *wsheet = sheet_new(1, 1);
    sheet_set(wsheet, 0, 0, "x");
    sheet_set_col_width(wsheet, 0, 12);
    sheet_set_col_width(wsheet, 2, 40);
    CHECK(ods_save(wsheet, "/tmp/tn_w.ods", &err) == 0, "ods_save with col widths");
    Sheet *wl = ods_load("/tmp/tn_w.ods", &err);
    CHECK(wl != NULL, "ods_load col widths");
    CHECK(wl && sheet_col_width(wl, 0) == 12, "col A width round-trips (12)");
    CHECK(wl && sheet_col_width(wl, 1) == 0,  "col B has no override");
    CHECK(wl && sheet_col_width(wl, 2) == 40, "col C width round-trips (40)");
    CHECK(wl && wl->dirty == 0, "loaded sheet is not dirty");
    sheet_free(wsheet);
    sheet_free(wl);

    /* BUG-6: sparse sheets must not bloat. A couple of cells with a far-flung
     * corner must round-trip yet stay small thanks to RLE empty cells/rows. */
    Sheet *sp = sheet_new(1, 1);
    sheet_set(sp, 0, 0, "foo");
    sheet_set(sp, 200, 100, "far");
    CHECK(ods_save(sp, "/tmp/tn_sparse.ods", &err) == 0, "ods_save sparse sheet");
    long fsz = -1;
    FILE *fp = fopen("/tmp/tn_sparse.ods", "rb");
    if (fp) { fseek(fp, 0, SEEK_END); fsz = ftell(fp); fclose(fp); }
    CHECK(fsz >= 0 && fsz < 20000, "sparse ODS stays small (< 20 KB, RLE)");
    Sheet *sl = ods_load("/tmp/tn_sparse.ods", &err);
    CHECK(sl && strcmp(sheet_get(sl, 0, 0), "foo") == 0, "sparse A1 round-trips");
    CHECK(sl && strcmp(sheet_get(sl, 200, 100), "far") == 0,
          "sparse far cell (row 200, col 100) round-trips");
    sheet_free(sp);
    sheet_free(sl);

    /* DEFLATE: highly repetitive content must compress (STORED couldn't) and
     * still round-trip through our reader. */
    Sheet *cmp = sheet_new(1, 1);
    char big[4096];
    memset(big, 'x', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    for (int r = 0; r < 30; r++) sheet_set(cmp, r, 0, big);   /* ~120 KB raw */
    CHECK(ods_save(cmp, "/tmp/tn_cmp.ods", &err) == 0, "ods_save (deflate)");
    long csz = -1;
    FILE *cf = fopen("/tmp/tn_cmp.ods", "rb");
    if (cf) { fseek(cf, 0, SEEK_END); csz = ftell(cf); fclose(cf); }
    CHECK(csz > 0 && csz < 4000, "deflated ODS << raw content (compression active)");
    Sheet *cl2 = ods_load("/tmp/tn_cmp.ods", &err);
    CHECK(cl2 && strcmp(sheet_get(cl2, 0, 0), big) == 0, "deflated round-trips A1");
    CHECK(cl2 && strcmp(sheet_get(cl2, 29, 0), big) == 0, "deflated round-trips A30");
    sheet_free(cmp);
    sheet_free(cl2);

    /* Sparse model: extent (O(populated)) + row-major iterator. */
    Sheet *it = sheet_new(1, 1);
    sheet_set(it, 5, 2, "c");
    sheet_set(it, 0, 0, "a");
    sheet_set(it, 0, 1, "b");
    int er = 0, ec = 0;
    sheet_extent(it, &er, &ec);
    CHECK(er == 6 && ec == 3, "sheet_extent reports 6x3");
    int nn = 0;
    CellRef *cr = sheet_cells_sorted(it, &nn);
    CHECK(nn == 3, "3 populated cells");
    CHECK(cr && cr[0].row == 0 && cr[0].col == 0 && cr[1].col == 1 &&
          cr[2].row == 5 && cr[2].col == 2, "cells row-major sorted");
    free(cr);
    sheet_set(it, 5, 2, "");                 /* clearing frees + shrinks extent */
    sheet_extent(it, &er, &ec);
    CHECK(er == 1 && ec == 2, "extent shrinks after clearing the far cell");
    sheet_free(it);

    /* Tall sparse sheet: a far cell must survive the ODS round-trip (the reader
     * must apply large number-rows-repeated, not cap it). */
    Sheet *tall = sheet_new(1, 1);
    sheet_set(tall, 0, 1, "near");
    sheet_set(tall, 999999, 0, "lonely");    /* row 1,000,000 */
    CHECK(ods_save(tall, "/tmp/tn_tall.ods", &err) == 0, "ods_save tall sparse");
    Sheet *tl = ods_load("/tmp/tn_tall.ods", &err);
    CHECK(tl && strcmp(sheet_get(tl, 0, 1), "near") == 0, "tall: near at B1");
    CHECK(tl && strcmp(sheet_get(tl, 999999, 0), "lonely") == 0,
          "tall: far cell survives at row 1,000,000");
    int tr = 0, tc = 0;
    sheet_extent(tl, &tr, &tc);
    CHECK(tr == 1000000, "tall: extent row count preserved on reload");
    sheet_free(tall);
    sheet_free(tl);

    sheet_free(s);
    sheet_free(c);
    sheet_free(o);

    /* DEFLATE inflate path: load an externally-compressed ODS if present. */
    if (1) {
        Sheet *d = ods_load("/tmp/tn_deflated.ods", &err);
        if (d) {
            CHECK(strcmp(sheet_get(d, 0, 0), "compressed") == 0,
                  "inflate: deflated ODS A1");
            CHECK(strcmp(sheet_get(d, 1, 0), "second\nrow") == 0,
                  "inflate: deflated ODS multi-line A2");
            sheet_free(d);
        } else {
            printf("skip: /tmp/tn_deflated.ods not present (%s)\n",
                   err ? err : "");
        }
    }

    /* JSON / HTML export (triplet format) */
    Sheet *js = sheet_new(1, 1);
    sheet_set(js, 0, 0, "foo");
    sheet_set(js, 2, 2, "ba\"r");        /* embedded quote must be escaped */
    CHECK(export_json(js, "/tmp/tn_x.json", &err) == 0, "export_json");
    char jb[1024] = {0};
    FILE *jf = fopen("/tmp/tn_x.json", "rb");
    size_t jn = jf ? fread(jb, 1, sizeof(jb) - 1, jf) : 0;
    if (jf) fclose(jf);
    jb[jn] = '\0';
    CHECK(strstr(jb, "[1,\"A\",\"foo\"]") != NULL, "json triplet A1");
    CHECK(strstr(jb, "[3,\"C\",\"ba\\\"r\"]") != NULL, "json triplet C3 + escape");
    CHECK(export_html(js, "/tmp/tn_x.html", &err) == 0, "export_html");
    sheet_free(js);

    /* Undo / redo stack */
    UndoStack u;
    memset(&u, 0, sizeof(u));
    undo_push(&u, 0, 0, "", "foo");
    undo_push(&u, 1, 0, "", "bar");
    int ur, uc; const char *ut;
    CHECK(undo_undo(&u, &ur, &uc, &ut) && ur == 1 && !strcmp(ut, ""),
          "undo: bar -> ''");
    CHECK(undo_undo(&u, &ur, &uc, &ut) && ur == 0 && !strcmp(ut, ""),
          "undo: foo -> ''");
    CHECK(!undo_undo(&u, &ur, &uc, &ut), "undo: nothing more");
    CHECK(undo_redo(&u, &ur, &uc, &ut) && !strcmp(ut, "foo"), "redo -> foo");
    undo_push(&u, 0, 0, "foo", "baz");   /* pushing discards the redo tail */
    CHECK(!undo_redo(&u, &ur, &uc, &ut), "redo tail discarded after push");
    undo_free(&u);

    printf("\n%s (%d failures)\n", fails ? "TESTS FAILED" : "ALL TESTS PASSED",
           fails);
    return fails ? 1 : 0;
}
