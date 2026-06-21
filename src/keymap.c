/* keymap.c — configurable key bindings.
 * SPDX-License-Identifier: MIT */
#include "keymap.h"

#include <ctype.h>
#include <ncurses.h>
#include <string.h>

/* ---- string parsing ---------------------------------------------- */

int keymap_parse_keyspec(const char *s) {
    while (*s == ' ' || *s == '\t') s++;

    /* Ctrl-<x> forms: "ctrl-l", "c-l", "^l" */
    const char *rest = NULL;
    if (strncasecmp(s, "ctrl-", 5) == 0)      rest = s + 5;
    else if (strncasecmp(s, "c-", 2) == 0)    rest = s + 2;
    else if (s[0] == '^' && s[1])             rest = s + 1;
    if (rest && rest[0]) {
        int c = toupper((unsigned char)rest[0]);
        return c & 0x1f;                      /* control code (ctrl-l -> 12) */
    }

    struct { const char *n; int k; } named[] = {
        {"enter", '\r'}, {"return", '\r'}, {"cr", '\r'},
        {"esc", 27}, {"escape", 27},
        {"space", ' '}, {"tab", '\t'},
        {"backspace", KEY_BACKSPACE}, {"bs", KEY_BACKSPACE},
        {"del", KEY_DC}, {"delete", KEY_DC},
        {"left", KEY_LEFT}, {"right", KEY_RIGHT},
        {"up", KEY_UP}, {"down", KEY_DOWN},
        {"home", KEY_HOME}, {"end", KEY_END},
    };
    for (size_t i = 0; i < sizeof(named) / sizeof(named[0]); i++)
        if (strcasecmp(s, named[i].n) == 0) return named[i].k;

    /* A single literal character. */
    if (s[0] && (s[1] == '\0' || s[1] == ' '))
        return (unsigned char)s[0];

    return -1;
}

static Action parse_action(const char *s) {
    struct { const char *n; Action a; } map[] = {
        {"left", ACT_LEFT}, {"right", ACT_RIGHT},
        {"up", ACT_UP}, {"down", ACT_DOWN},
        {"row-start", ACT_ROW_START}, {"row-end", ACT_ROW_END},
        {"goto-top", ACT_GOTO_TOP}, {"goto-bottom", ACT_GOTO_BOTTOM},
        {"edit", ACT_EDIT}, {"clear-cell", ACT_CLEAR},
        {"col-wider", ACT_COL_WIDER}, {"col-narrower", ACT_COL_NARROWER},
        {"command", ACT_COMMAND}, {"undo", ACT_UNDO}, {"redo", ACT_REDO},
        {"paste", ACT_PASTE},
        {"search", ACT_SEARCH}, {"search-next", ACT_SEARCH_NEXT},
        {"search-prev", ACT_SEARCH_PREV},
    };
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
        if (strcasecmp(s, map[i].n) == 0) return map[i].a;
    return ACT_NONE;
}

/* ---- table operations -------------------------------------------- */

static void bind_key(Keymap *km, int key, int action) {
    if (key < 0) return;
    for (int i = 0; i < km->n; i++)            /* replace existing */
        if (km->b[i].key == key) { km->b[i].action = action; return; }
    if (km->n < KEYMAP_MAX)
        km->b[km->n++] = (KeyBinding){ key, action };
}

int keymap_bind(Keymap *km, const char *action_name, const char *keyspec) {
    Action a = parse_action(action_name);
    int key = keymap_parse_keyspec(keyspec);
    if (a == ACT_NONE || key < 0) return -1;
    bind_key(km, key, a);
    return 0;
}

Action keymap_lookup(const Keymap *km, int key) {
    for (int i = 0; i < km->n; i++)
        if (km->b[i].key == key) return (Action)km->b[i].action;
    return ACT_NONE;
}

void keymap_set_defaults(Keymap *km) {
    km->n = 0;
    bind_key(km, 'h', ACT_LEFT);  bind_key(km, KEY_LEFT,  ACT_LEFT);
    bind_key(km, 'l', ACT_RIGHT); bind_key(km, KEY_RIGHT, ACT_RIGHT);
    bind_key(km, 'k', ACT_UP);    bind_key(km, KEY_UP,    ACT_UP);
    bind_key(km, 'j', ACT_DOWN);  bind_key(km, KEY_DOWN,  ACT_DOWN);
    bind_key(km, '\r', ACT_DOWN); /* Enter moves down in NORMAL */
    bind_key(km, '0', ACT_ROW_START); bind_key(km, KEY_HOME, ACT_ROW_START);
    bind_key(km, '$', ACT_ROW_END);   bind_key(km, KEY_END,  ACT_ROW_END);
    bind_key(km, 'G', ACT_GOTO_BOTTOM);
    bind_key(km, 'i', ACT_EDIT);
    bind_key(km, 'x', ACT_CLEAR);
    bind_key(km, 12, ACT_COL_WIDER);                       /* Ctrl-l */
    bind_key(km, 8,  ACT_COL_NARROWER);                    /* Ctrl-h */
    bind_key(km, KEY_BACKSPACE, ACT_COL_NARROWER);
    bind_key(km, ':', ACT_COMMAND);
    bind_key(km, 'u', ACT_UNDO);
    bind_key(km, 18, ACT_REDO);                            /* Ctrl-r */
    bind_key(km, 'p', ACT_PASTE);
    bind_key(km, '/', ACT_SEARCH);
    bind_key(km, 'n', ACT_SEARCH_NEXT);
    bind_key(km, 'N', ACT_SEARCH_PREV);
    /* `gg` (top), `dd` (cut) and `yy` (yank) remain fixed two-key sequences. */
}
