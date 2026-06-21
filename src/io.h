/* io.h — file loading/saving dispatch and format backends.
 * SPDX-License-Identifier: MIT */
#ifndef TN_IO_H
#define TN_IO_H

#include "model.h"

/* Each loader returns a newly-allocated Sheet on success, or NULL on failure
 * (errmsg, if non-NULL, receives a static description). Each saver returns 0
 * on success, -1 on failure. */

Sheet *csv_load(const char *path, const char **errmsg);
int    csv_save(const Sheet *s, const char *path, const char **errmsg);

Sheet *ods_load(const char *path, const char **errmsg);
int    ods_save(const Sheet *s, const char *path, const char **errmsg);

/* Dispatch by filename extension (.ods or .csv; defaults to ODS). */
Sheet *io_load(const char *path, const char **errmsg);
int    io_save(const Sheet *s, const char *path, const char **errmsg);

/* Exports (lossy: cell text only). JSON is the triplet format
 * [[row,"Col","text"], ...]; HTML is a <table>. */
int    export_json(const Sheet *s, const char *path, const char **errmsg);
int    export_html(const Sheet *s, const char *path, const char **errmsg);

/* Headless inspectors — write JSON to an open stream (used by the CLI flags).
 * cells: triplets of every non-empty cell; columns: distinct non-empty column
 * labels; lines: distinct non-empty 1-based row numbers. */
#include <stdio.h>
void   export_cells_json(const Sheet *s, FILE *f);
void   export_columns_json(const Sheet *s, FILE *f);
void   export_lines_json(const Sheet *s, FILE *f);

#endif /* TN_IO_H */
