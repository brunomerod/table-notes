/* editbuf.c — tiny growable text buffer for editing.
 * SPDX-License-Identifier: MIT */
#include "app.h"

#include <stdlib.h>
#include <string.h>

static int ensure(EditBuf *e, int need) {
    if (need + 1 <= e->cap) return 0;
    int nc = e->cap ? e->cap * 2 : 32;
    while (nc < need + 1) nc *= 2;
    char *np = realloc(e->p, nc);
    if (!np) return -1;
    e->p = np; e->cap = nc;
    return 0;
}

void editbuf_clear(EditBuf *e) {
    e->len = 0; e->cursor = 0;
    if (e->p) e->p[0] = '\0';
}

void editbuf_set(EditBuf *e, const char *s) {
    int n = s ? (int)strlen(s) : 0;
    if (ensure(e, n)) return;
    if (s) memcpy(e->p, s, n);
    e->p[n] = '\0';
    e->len = n;
    e->cursor = n;
}

void editbuf_insert(EditBuf *e, const char *s) {
    int n = (int)strlen(s);
    if (n == 0) return;
    if (ensure(e, e->len + n)) return;
    memmove(e->p + e->cursor + n, e->p + e->cursor, e->len - e->cursor);
    memcpy(e->p + e->cursor, s, n);
    e->len += n;
    e->cursor += n;
    e->p[e->len] = '\0';
}

/* Step back over one UTF-8 character (handles continuation bytes). */
static int prev_char_bytes(const EditBuf *e) {
    if (e->cursor == 0) return 0;
    int i = e->cursor - 1;
    while (i > 0 && ((unsigned char)e->p[i] & 0xC0) == 0x80) i--;
    return e->cursor - i;
}

void editbuf_backspace(EditBuf *e) {
    if (e->cursor == 0) return;
    int b = prev_char_bytes(e);
    memmove(e->p + e->cursor - b, e->p + e->cursor, e->len - e->cursor);
    e->len -= b;
    e->cursor -= b;
    e->p[e->len] = '\0';
}

void editbuf_delete(EditBuf *e) {
    if (e->cursor >= e->len) return;
    int b = 1;
    while (e->cursor + b < e->len &&
           ((unsigned char)e->p[e->cursor + b] & 0xC0) == 0x80) b++;
    memmove(e->p + e->cursor, e->p + e->cursor + b, e->len - e->cursor - b);
    e->len -= b;
    e->p[e->len] = '\0';
}

void editbuf_delete_word(EditBuf *e) {
    if (e->cursor == 0) return;
    int i = e->cursor;
    while (i > 0 && e->p[i - 1] == ' ') i--;          /* trailing spaces */
    while (i > 0 && e->p[i - 1] != ' ' && e->p[i - 1] != '\n') i--; /* the word */
    int del = e->cursor - i;
    memmove(e->p + i, e->p + e->cursor, e->len - e->cursor);
    e->len -= del;
    e->cursor = i;
    e->p[e->len] = '\0';
}

void editbuf_free(EditBuf *e) {
    free(e->p);
    e->p = NULL; e->len = e->cap = e->cursor = 0;
}
