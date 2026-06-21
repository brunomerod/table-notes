/* model.c — in-memory sheet implementation (sparse hash storage).
 * SPDX-License-Identifier: MIT */
#include "model.h"

#include <stdlib.h>
#include <string.h>

typedef struct CellEntry {
    int row, col;
    char *text;                 /* never NULL while in the table */
    struct CellEntry *next;     /* chaining */
} CellEntry;

static char *dup_str(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

/* Mix (row, col) into a bucket index. nbuckets is always a power of two. */
static unsigned cell_hash(int row, int col) {
    unsigned h = (unsigned)row * 73856093u ^ (unsigned)col * 19349663u;
    h ^= h >> 16;
    return h;
}

Sheet *sheet_new(int rows, int cols) {
    if (rows < 1) rows = 1;
    if (cols < 1) cols = 1;
    Sheet *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->nbuckets = 64;
    s->buckets = calloc((size_t)s->nbuckets, sizeof(*s->buckets));
    s->col_w   = calloc((size_t)cols, sizeof(int));
    if (!s->buckets || !s->col_w) {
        free(s->buckets); free(s->col_w); free(s); return NULL;
    }
    s->rows = rows;
    s->cols = cols;
    return s;
}

void sheet_free(Sheet *s) {
    if (!s) return;
    for (int i = 0; i < s->nbuckets; i++) {
        CellEntry *e = s->buckets[i];
        while (e) { CellEntry *n = e->next; free(e->text); free(e); e = n; }
    }
    free(s->buckets);
    free(s->col_w);
    free(s->filename);
    free(s->sheet_name);
    free(s);
}

void sheet_ensure(Sheet *s, int rows, int cols) {
    if (!s) return;
    if (cols > s->cols) {                       /* grow the per-column widths */
        int *cw = realloc(s->col_w, (size_t)cols * sizeof(int));
        if (!cw) return;
        for (int c = s->cols; c < cols; c++) cw[c] = 0;
        s->col_w = cw;
        s->cols = cols;
    }
    if (rows > s->rows) s->rows = rows;
}

static CellEntry *find_entry(const Sheet *s, int r, int c) {
    unsigned idx = cell_hash(r, c) & (unsigned)(s->nbuckets - 1);
    for (CellEntry *e = s->buckets[idx]; e; e = e->next)
        if (e->row == r && e->col == c) return e;
    return NULL;
}

const char *sheet_get(const Sheet *s, int r, int c) {
    if (!s || r < 0 || c < 0) return "";
    CellEntry *e = find_entry(s, r, c);
    return e ? e->text : "";
}

/* Grow and rehash when the table gets crowded (load factor ~1). */
static void maybe_grow(Sheet *s) {
    if (s->count < s->nbuckets) return;
    int nb = s->nbuckets * 2;
    CellEntry **nbk = calloc((size_t)nb, sizeof(*nbk));
    if (!nbk) return;                            /* keep the old table on OOM */
    for (int i = 0; i < s->nbuckets; i++) {
        CellEntry *e = s->buckets[i];
        while (e) {
            CellEntry *n = e->next;
            unsigned idx = cell_hash(e->row, e->col) & (unsigned)(nb - 1);
            e->next = nbk[idx];
            nbk[idx] = e;
            e = n;
        }
    }
    free(s->buckets);
    s->buckets = nbk;
    s->nbuckets = nb;
}

void sheet_set(Sheet *s, int r, int c, const char *text) {
    if (!s || r < 0 || c < 0) return;
    sheet_ensure(s, r + 1, c + 1);
    int empty = !(text && text[0]);

    unsigned idx = cell_hash(r, c) & (unsigned)(s->nbuckets - 1);
    CellEntry *prev = NULL, *e = s->buckets[idx];
    while (e && !(e->row == r && e->col == c)) { prev = e; e = e->next; }

    if (e) {                                     /* existing cell */
        if (empty) {                             /* clear -> unlink + free */
            if (prev) prev->next = e->next; else s->buckets[idx] = e->next;
            free(e->text); free(e);
            s->count--;
        } else {                                 /* replace text */
            char *nt = dup_str(text);
            if (!nt) return;
            free(e->text);
            e->text = nt;
        }
    } else if (!empty) {                         /* new cell */
        CellEntry *ne = malloc(sizeof(*ne));
        if (!ne) return;
        ne->row = r; ne->col = c;
        ne->text = dup_str(text);
        if (!ne->text) { free(ne); return; }
        ne->next = s->buckets[idx];
        s->buckets[idx] = ne;
        s->count++;
        maybe_grow(s);
    }
    s->dirty = 1;
}

void sheet_set_filename(Sheet *s, const char *name) {
    if (!s) return;
    char *copy = dup_str(name);   /* dup first: name may alias s->filename */
    free(s->filename);
    s->filename = copy;
}

void sheet_set_sheet_name(Sheet *s, const char *name) {
    if (!s) return;
    char *copy = dup_str(name);   /* dup first: name may alias s->sheet_name */
    free(s->sheet_name);
    s->sheet_name = copy;
}

int sheet_col_width(const Sheet *s, int c) {
    if (!s || c < 0 || c >= s->cols) return 0;
    return s->col_w[c];
}

void sheet_set_col_width(Sheet *s, int c, int w) {
    if (!s || c < 0) return;
    sheet_ensure(s, 1, c + 1);
    if (c >= s->cols) return;
    s->col_w[c] = w;
    s->dirty = 1;
}

void sheet_extent(const Sheet *s, int *rows, int *cols) {
    int mr = 0, mc = 0;
    if (s) {
        for (int i = 0; i < s->nbuckets; i++)
            for (CellEntry *e = s->buckets[i]; e; e = e->next) {
                if (e->row + 1 > mr) mr = e->row + 1;
                if (e->col + 1 > mc) mc = e->col + 1;
            }
    }
    if (rows) *rows = mr;
    if (cols) *cols = mc;
}

static int cellref_cmp(const void *a, const void *b) {
    const CellRef *x = a, *y = b;
    if (x->row != y->row) return x->row < y->row ? -1 : 1;
    if (x->col != y->col) return x->col < y->col ? -1 : 1;
    return 0;
}

CellRef *sheet_cells_sorted(const Sheet *s, int *n) {
    int cnt = s ? s->count : 0;
    if (n) *n = cnt;
    if (cnt == 0) return NULL;
    CellRef *out = malloc((size_t)cnt * sizeof(*out));
    if (!out) { if (n) *n = 0; return NULL; }
    int k = 0;
    for (int i = 0; i < s->nbuckets; i++)
        for (CellEntry *e = s->buckets[i]; e; e = e->next) {
            out[k].row = e->row; out[k].col = e->col; out[k].text = e->text;
            k++;
        }
    qsort(out, (size_t)cnt, sizeof(*out), cellref_cmp);
    return out;
}
