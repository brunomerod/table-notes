/* app.h — shared application state.
 * SPDX-License-Identifier: MIT */
#ifndef TN_APP_H
#define TN_APP_H

#include "model.h"
#include "config.h"
#include "undo.h"

typedef enum { MODE_NORMAL, MODE_INSERT, MODE_COMMAND, MODE_SEARCH } Mode;

/* A small growable text buffer used for in-cell editing and the command line. */
typedef struct {
    char  *p;
    int    len;     /* bytes used (excluding NUL) */
    int    cap;
    int    cursor;  /* byte offset of insertion point */
} EditBuf;

typedef struct {
    Sheet  *sheet;
    Config  cfg;

    Mode    mode;
    int     cur_row, cur_col;   /* active cell */
    int     top_row, left_col;  /* viewport origin */

    EditBuf edit;               /* INSERT mode buffer */
    EditBuf cmd;                /* COMMAND mode buffer (includes leading ':') */

    char    status[384];        /* transient status / error message */
    int     pending_g;          /* saw 'g', waiting for second 'g' */
    int     pending_d;          /* saw 'd', waiting for second 'd' */
    int     pending_y;          /* saw 'y', waiting for second 'y' */

    UndoStack undo;             /* cell-change history (u / Ctrl-r) */
    char    *yank;              /* yank register (one cell), NULL = empty */
    char    search[256];        /* last search pattern (for n / N) */

    int     quit;
} App;

void editbuf_clear(EditBuf *e);
void editbuf_set(EditBuf *e, const char *s);
void editbuf_insert(EditBuf *e, const char *s);
void editbuf_backspace(EditBuf *e);
void editbuf_delete(EditBuf *e);
void editbuf_delete_word(EditBuf *e);   /* delete the word before the cursor */
void editbuf_free(EditBuf *e);

#endif /* TN_APP_H */
