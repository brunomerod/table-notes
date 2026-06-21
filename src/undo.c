/* undo.c — cell-level undo/redo stack.
 * SPDX-License-Identifier: MIT */
#include "undo.h"

#include <stdlib.h>
#include <string.h>

static char *dup0(const char *s) {
    if (!s) s = "";
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

/* Drop any records past the current position (the redo tail). */
static void free_tail(UndoStack *u) {
    for (int i = u->pos; i < u->n; i++) {
        free(u->v[i].before);
        free(u->v[i].after);
    }
    u->n = u->pos;
}

void undo_push(UndoStack *u, int row, int col,
               const char *before, const char *after) {
    free_tail(u);
    if (u->n + 1 > u->cap) {
        int nc = u->cap ? u->cap * 2 : 16;
        UndoRec *nv = realloc(u->v, (size_t)nc * sizeof(*nv));
        if (!nv) return;                 /* on OOM, just drop the record */
        u->v = nv; u->cap = nc;
    }
    u->v[u->n].row = row;
    u->v[u->n].col = col;
    u->v[u->n].before = dup0(before);
    u->v[u->n].after = dup0(after);
    u->n++;
    u->pos = u->n;
}

int undo_can_undo(const UndoStack *u) { return u->pos > 0; }
int undo_can_redo(const UndoStack *u) { return u->pos < u->n; }

int undo_undo(UndoStack *u, int *row, int *col, const char **text) {
    if (u->pos <= 0) return 0;
    u->pos--;
    UndoRec *r = &u->v[u->pos];
    *row = r->row; *col = r->col; *text = r->before;
    return 1;
}

int undo_redo(UndoStack *u, int *row, int *col, const char **text) {
    if (u->pos >= u->n) return 0;
    UndoRec *r = &u->v[u->pos];
    *row = r->row; *col = r->col; *text = r->after;
    u->pos++;
    return 1;
}

void undo_free(UndoStack *u) {
    for (int i = 0; i < u->n; i++) {
        free(u->v[i].before);
        free(u->v[i].after);
    }
    free(u->v);
    u->v = NULL; u->n = u->cap = u->pos = 0;
}
