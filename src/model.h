/* model.h — in-memory sheet of multi-line text cells.
 * SPDX-License-Identifier: MIT */
#ifndef TN_MODEL_H
#define TN_MODEL_H

#include <stddef.h>

/* Cells are stored sparsely: only non-empty cells occupy memory, so a tall or
 * far-flung sheet (e.g. one value at row 1,000,000) costs O(populated cells),
 * not O(rows x cols). `rows`/`cols` are the logical bounds the user has
 * navigated to (grown by sheet_ensure); they do not imply allocation. */
struct CellEntry;   /* opaque hash node, defined in model.c */

typedef struct {
    struct CellEntry **buckets;  /* hash table of populated cells (sparse) */
    int    nbuckets;
    int    count;       /* number of populated cells */

    int   *col_w;       /* per-column width override (0 = default), size cols */
    int    rows;        /* logical row bound (navigated extent)  */
    int    cols;        /* logical col bound                      */
    char  *filename;    /* owning copy, or NULL for an unnamed buffer */
    char  *sheet_name;  /* table name (from ODS), or NULL */
    int    dirty;       /* unsaved changes */
} Sheet;

/* A populated cell, as returned by sheet_cells_sorted. `text` is owned by the
 * sheet and valid until the next mutation. */
typedef struct { int row, col; const char *text; } CellRef;

/* Create an empty sheet with at least the given dimensions (min 1x1). */
Sheet *sheet_new(int rows, int cols);
void   sheet_free(Sheet *s);

/* Ensure the logical bounds are at least (rows x cols). Cheap: no grid alloc. */
void   sheet_ensure(Sheet *s, int rows, int cols);

/* Returns the cell text (never NULL; returns "" for empty/out-of-range). */
const char *sheet_get(const Sheet *s, int r, int c);

/* Set cell text (copies the string). Grows the bounds if needed. Marks dirty.
 * Passing NULL or "" clears the cell (frees its storage). */
void   sheet_set(Sheet *s, int r, int c, const char *text);

/* Replace the owned filename (copies). NULL clears it. */
void   sheet_set_filename(Sheet *s, const char *name);
void   sheet_set_sheet_name(Sheet *s, const char *name);

/* Per-column width override (in characters). 0 means "no override; use the
 * configured default". sheet_set_col_width grows the bounds if needed. */
int    sheet_col_width(const Sheet *s, int c);
void   sheet_set_col_width(Sheet *s, int c, int w);

/* Exact used extent covering all non-empty cells, in O(populated cells).
 * Writes the row/col counts (0 if the sheet is empty). */
void   sheet_extent(const Sheet *s, int *rows, int *cols);

/* Snapshot of all populated cells in row-major (row, then col) order. Returns a
 * malloc'd array of *n CellRef; the caller frees the array (not the texts). */
CellRef *sheet_cells_sorted(const Sheet *s, int *n);

#endif /* TN_MODEL_H */
