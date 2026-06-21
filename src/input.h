/* input.h — modal key handling.
 * SPDX-License-Identifier: MIT */
#ifndef TN_INPUT_H
#define TN_INPUT_H

#include "app.h"

/* Process one key. Updates app state (may set app->quit). */
void input_handle(App *app, int ch);

#endif /* TN_INPUT_H */
