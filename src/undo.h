/* undo.h — cell-level undo/redo stack.
 * SPDX-License-Identifier: MIT
 *
 * Each record is a single cell change (row, col, text before, text after).
 * `pos` is the number of records currently applied: undo steps it back, redo
 * forward, and pushing a new record discards any redo tail. This keeps undo
 * pure (no UI/curses dependency) so it can be unit-tested on its own. */
#ifndef TN_UNDO_H
#define TN_UNDO_H

typedef struct { int row, col; char *before, *after; } UndoRec;
typedef struct { UndoRec *v; int n, cap, pos; } UndoStack;

/* Record a change of cell (row,col) from `before` to `after`. Both are copied;
 * NULL is treated as "". Discards the redo tail. */
void undo_push(UndoStack *u, int row, int col, const char *before, const char *after);

int  undo_can_undo(const UndoStack *u);
int  undo_can_redo(const UndoStack *u);

/* Pop one step. On success returns 1 and fills row, col and text with the
 * value the cell should be restored to (the `before` for undo, the `after` for
 * redo). The caller applies it to the sheet WITHOUT recording a new change. */
int  undo_undo(UndoStack *u, int *row, int *col, const char **text);
int  undo_redo(UndoStack *u, int *row, int *col, const char **text);

void undo_free(UndoStack *u);

#endif /* TN_UNDO_H */
