/* ui.h — ncurses rendering.
 * SPDX-License-Identifier: MIT */
#ifndef TN_UI_H
#define TN_UI_H

#include "app.h"

void ui_init(const Config *cfg);
void ui_teardown(void);
void ui_draw(App *app);

/* Spreadsheet-style column label: 0->A, 25->Z, 26->AA, ... Writes into buf. */
void ui_col_label(int col, char *buf, size_t bufsz);

/* Parse an A1-style cell address (e.g. "B3", "AA12") into 0-based row/col.
 * Returns 0 on success, -1 on a malformed address. */
int ui_parse_cell(const char *s, int *row, int *col);

#endif /* TN_UI_H */
