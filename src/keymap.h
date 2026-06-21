/* keymap.h — configurable NORMAL-mode key bindings.
 * SPDX-License-Identifier: MIT */
#ifndef TN_KEYMAP_H
#define TN_KEYMAP_H

/* Logical NORMAL-mode actions that can be bound to keys. INSERT/COMMAND mode
 * keys (typing, Esc, Backspace, the `:` command line) are structural and stay
 * fixed. */
typedef enum {
    ACT_NONE = 0,
    ACT_LEFT, ACT_RIGHT, ACT_UP, ACT_DOWN,
    ACT_ROW_START, ACT_ROW_END,
    ACT_GOTO_TOP, ACT_GOTO_BOTTOM,
    ACT_EDIT, ACT_CLEAR,
    ACT_COL_WIDER, ACT_COL_NARROWER,
    ACT_COMMAND, ACT_UNDO, ACT_REDO,
    ACT_PASTE,
    ACT_SEARCH, ACT_SEARCH_NEXT, ACT_SEARCH_PREV,
    ACT_COUNT
} Action;

#define KEYMAP_MAX 96

typedef struct { int key; int action; } KeyBinding;
typedef struct { KeyBinding b[KEYMAP_MAX]; int n; } Keymap;

/* Install the built-in default bindings (clears any existing). */
void keymap_set_defaults(Keymap *km);

/* Bind a key (given as a keyspec string, e.g. "i", "enter", "ctrl-l", "left")
 * to an action (e.g. "edit", "down", "col-wider"). Replaces any existing
 * binding for that key. Returns 0 on success, -1 if the action or keyspec is
 * unrecognised (or the table is full). */
int keymap_bind(Keymap *km, const char *action_name, const char *keyspec);

/* Return the action bound to key, or ACT_NONE. */
Action keymap_lookup(const Keymap *km, int key);

/* Parse a keyspec string to a key code (>=0), or -1 if unrecognised. */
int keymap_parse_keyspec(const char *s);

#endif /* TN_KEYMAP_H */
