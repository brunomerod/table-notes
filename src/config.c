/* config.c — XDG-style config discovery and INI parsing.
 * SPDX-License-Identifier: MIT */
#include "config.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_defaults(Config *cfg) {
    /* Concrete dark-theme defaults (shown commented in config.example so the
     * user can see the current value and tweak it). */
    cfg->sheet_bg    = 0x1e1e1e;
    cfg->font_fg     = 0xd4d4d4;
    cfg->header_bg   = 0x393939;
    cfg->header_fg   = 0xd4d4d4;
    cfg->linenum_bg  = 0x2a2a2a;
    cfg->linenum_fg  = 0x888888;
    cfg->hl_bg       = 0x264f78;
    cfg->hl_fg       = 0xffffff;
    cfg->hl_bold     = 0;                 /* bold off by default */
    cfg->status_bg   = 0x393939;
    cfg->status_fg   = 0xd4d4d4;
    cfg->sep_show    = 0;                 /* hidden by default */
    snprintf(cfg->sep_char, sizeof(cfg->sep_char), "%s", "|");
    cfg->sep_color   = 0x000000;

    cfg->cell_padding[0] = cfg->cell_padding[1] =
    cfg->cell_padding[2] = cfg->cell_padding[3] = 2;   /* all sides */
    cfg->col_width    = 50;   /* wide default; override with default-col-width */
    cfg->font[0]      = '\0';
    cfg->font_size    = 0;
    keymap_set_defaults(&cfg->keymap);
}

/* Parse a colour value: "#rrggbb" -> packed 0xRRGGBB; "default"/"none" ->
 * TN_COLOR_DEFAULT. Returns `fallback` on anything malformed. */
static int parse_color(const char *v, int fallback) {
    if (strcasecmp(v, "default") == 0 || strcasecmp(v, "none") == 0)
        return TN_COLOR_DEFAULT;
    if (v[0] == '#') v++;
    size_t n = strlen(v);
    if (n != 6) return fallback;
    int rgb = 0;
    for (size_t i = 0; i < 6; i++) {
        char c = v[i];
        int d;
        if      (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return fallback;
        rgb = (rgb << 4) | d;
    }
    return rgb;
}

/* CSS-style padding into out[top,right,bottom,left]. Accepts a single number
 * ("2") or a 1-4 value list, optionally bracketed and comma/space separated
 * ("[1,2]", "1 2 3 4"). Expansion follows CSS:
 *   1 -> all sides;  2 -> [v,h];  3 -> [t,h,b];  4 -> [t,r,b,l].
 * Leaves out[] untouched if nothing parses. */
static void parse_padding(const char *val, int out[4]) {
    int v[4], n = 0;
    const char *p = val;
    while (*p && n < 4) {
        while (*p && (*p == ' ' || *p == '\t' || *p == ',' ||
                      *p == '[' || *p == ']')) p++;
        if (*p < '0' || *p > '9') { if (*p) p++; continue; }
        v[n++] = atoi(p);
        while (*p >= '0' && *p <= '9') p++;
    }
    if (n == 0) return;
    if      (n == 1) { out[0] = out[1] = out[2] = out[3] = v[0]; }
    else if (n == 2) { out[0] = out[2] = v[0]; out[1] = out[3] = v[1]; }
    else if (n == 3) { out[0] = v[0]; out[1] = out[3] = v[1]; out[2] = v[2]; }
    else             { out[0] = v[0]; out[1] = v[1]; out[2] = v[2]; out[3] = v[3]; }
    for (int i = 0; i < 4; i++) if (out[i] < 0) out[i] = 0;
}

static int parse_bool(const char *v, int fallback) {
    if (!strcasecmp(v, "true")  || !strcasecmp(v, "yes") || !strcmp(v, "1"))
        return 1;
    if (!strcasecmp(v, "false") || !strcasecmp(v, "no")  || !strcmp(v, "0"))
        return 0;
    return fallback;
}

static char *trim(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    if (!*s) return s;
    char *end = s + strlen(s) - 1;
    while (end > s && isspace((unsigned char)*end)) *end-- = '\0';
    return s;
}

static void apply_kv(Config *cfg, const char *key, const char *val) {
    /* Colours (pure hex). British "colour" is canonical; American "color" and
     * the original v1 key names are accepted as aliases. */
    if      (!strcmp(key, "sheet-background") || !strcmp(key, "background-color"))
        cfg->sheet_bg = parse_color(val, cfg->sheet_bg);
    else if (!strcmp(key, "font-colour") || !strcmp(key, "font-color"))
        cfg->font_fg = parse_color(val, cfg->font_fg);
    else if (!strcmp(key, "column-header-background"))
        cfg->header_bg = parse_color(val, cfg->header_bg);
    else if (!strcmp(key, "column-header-font-colour") ||
             !strcmp(key, "column-header-font-color"))
        cfg->header_fg = parse_color(val, cfg->header_fg);
    else if (!strcmp(key, "line-number-background"))
        cfg->linenum_bg = parse_color(val, cfg->linenum_bg);
    else if (!strcmp(key, "line-number-font-colour") ||
             !strcmp(key, "line-number-font-color"))
        cfg->linenum_fg = parse_color(val, cfg->linenum_fg);
    else if (!strcmp(key, "highlighted-cell-background"))
        cfg->hl_bg = parse_color(val, cfg->hl_bg);
    else if (!strcmp(key, "highlighted-cell-font-colour") ||
             !strcmp(key, "highlighted-cell-font-color"))
        cfg->hl_fg = parse_color(val, cfg->hl_fg);
    else if (!strcmp(key, "highlighted-cell-bold"))
        cfg->hl_bold = parse_bool(val, cfg->hl_bold);
    else if (!strcmp(key, "status-bar-background"))
        cfg->status_bg = parse_color(val, cfg->status_bg);
    else if (!strcmp(key, "status-bar-font-colour") ||
             !strcmp(key, "status-bar-font-color"))
        cfg->status_fg = parse_color(val, cfg->status_fg);
    /* Column separators */
    else if (!strcmp(key, "column-separator"))
        cfg->sep_show = (!strcasecmp(val, "shown") || !strcasecmp(val, "visible")
                         || parse_bool(val, 0)) ? 1 : 0;
    else if (!strcmp(key, "column-separator-char"))
        snprintf(cfg->sep_char, sizeof(cfg->sep_char), "%s", val[0] ? val : "|");
    else if (!strcmp(key, "column-separator-colour") ||
             !strcmp(key, "column-separator-color"))
        cfg->sep_color = parse_color(val, cfg->sep_color);
    /* Layout */
    else if (!strcmp(key, "cell-padding"))
        parse_padding(val, cfg->cell_padding);
    else if (!strcmp(key, "default-col-width") || !strcmp(key, "col-width"))
        cfg->col_width = atoi(val) > 0 ? atoi(val) : cfg->col_width;
    /* terminal-owned, accepted but ignored: */
    else if (!strcmp(key, "font"))
        snprintf(cfg->font, sizeof(cfg->font), "%s", val);
    else if (!strcmp(key, "font-size"))
        cfg->font_size = atoi(val);
    /* unknown keys are silently ignored for forward-compatibility */
}

static int parse_file(Config *cfg, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[512];
    int in_keymap = 0;
    while (fgets(line, sizeof(line), f)) {
        char *p = trim(line);
        if (!*p || *p == '#' || *p == ';') continue;
        if (*p == '[') {                       /* section header */
            in_keymap = (strncasecmp(p, "[keymap]", 8) == 0);
            continue;
        }
        char *eq = strchr(p, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = trim(p);
        char *val = trim(eq + 1);
        if (in_keymap)
            keymap_bind(&cfg->keymap, key, val);   /* action = keyspec */
        else
            apply_kv(cfg, key, val);
    }
    fclose(f);
    return 1;
}

void config_load(Config *cfg) {
    set_defaults(cfg);

    /* System-wide first (lowest priority). */
    parse_file(cfg, "/etc/table-notes/config");

    /* User config: $XDG_CONFIG_HOME/table-notes/config,
     * falling back to ~/.config/table-notes/config. */
    char path[1024];
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0]) {
        snprintf(path, sizeof(path), "%s/table-notes/config", xdg);
        parse_file(cfg, path);
    } else {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            snprintf(path, sizeof(path), "%s/.config/table-notes/config", home);
            parse_file(cfg, path);
        }
    }
}
