# Table Notes
This project is inspired by SC-IM.

This is a note taking app presented as a table. Much like calc but streamlined for note taking. But with no calculation, no formulas.

The main working file type is ODS. And csv as a secondary file type.

## Build & run

Requires a C compiler, `ncursesw`, and `zlib` (for ODS compression).

```sh
make            # builds ./table-notes
./table-notes [-a|--at <cell>] [file.ods | file.csv]
make test       # run the I/O smoke tests
```

`-a` / `--at <cell>` opens with the cursor at an A1-style address, e.g.
`table-notes --at C5 notes.ods`.

## Headless / scripting

These run without the UI and print to stdout (or edit a file in place) — handy
for inspecting or populating notes from scripts. The JSON is a **triplet**
format `[[row, "Col", "text"], …]` (1-based row, column letter, cell text):

```sh
table-notes -ne  | --non-empty-cells   <file>   # [[1,"A","foo"],[1000,"HHZ","bar"]]
table-notes -nec | --non-empty-columns <file>   # ["A","HHZ"]
table-notes -nel | --non-empty-lines   <file>   # [1,1000]
table-notes -i   | --insert <cell> <text> <file>  # set a cell and save the file
```

`-i` creates the file if it doesn't exist, e.g.
`table-notes -i B1 "June 15, 2026" notes.ods`.

## File formats

- **ODS** (primary) — read and written with a small **hand-rolled** zip + XML
  layer (no third-party libraries beyond `ncursesw`/`zlib`). Output is
  **DEFLATE-compressed** and uses run-length encoding for empty cells/rows, so
  files stay compact; per-column widths are preserved. Only the first sheet is
  used. Reading supports both stored and deflated entries.
- **CSV** (secondary) — RFC4180-ish, with quoted fields for embedded commas,
  quotes, and newlines (multi-line cells). No styling/width metadata.
- **Export** (lossy, cell text only) via `:export <file>`: `.json` (the triplet
  format above) or `.html` (a `<table>`).

## Keys

- **Navigation (NORMAL):** `h j k l` or arrows, `gg` top, `G` bottom,
  `0`/`$` row start/end, `Enter` moves to the cell below.
- **Column width:** `Ctrl-l` widen, `Ctrl-h` narrow — affects **only the current
  column** (default via `default-col-width`). Per-column widths are saved in ODS
  files (not CSV).
- **Edit:** `i` starts editing the current cell (in NORMAL, `Enter` does **not**
  edit — it just moves down). While editing: `Enter` commits the cell, moves to
  the cell below, and **keeps editing there** (stays in INSERT, like LibreOffice
  Calc — type, `Enter`, type, `Enter`, … straight down a column); `Alt+Enter`
  inserts a newline inside the cell (multi-line cells); `Ctrl-w` deletes the
  word before the cursor; `Esc` commits in place and returns to NORMAL.
- **Yank / paste / clear:** `yy` yank cell, `p` paste, `dd` cut (yank+clear),
  `x` clear.
- **Undo / redo:** `u` undo, `Ctrl-r` redo (cell changes).
- **Search:** `/pattern`, then `n` / `N` for next / previous match.
- **Commands:** `:w [file]`, `:q`, `:q!`, `:wq`/`:x`, `:e <file>`,
  `:export <file>` (`.json` triplets or `.html` table).

## Configuration

**Where the config goes.** On startup the app reads these paths, in order
(later ones override earlier ones):

1. `/etc/table-notes/config` — system-wide (lowest priority)
2. `$XDG_CONFIG_HOME/table-notes/config` — if `XDG_CONFIG_HOME` is set
3. `~/.config/table-notes/config` — otherwise (the usual per-user location)

> The app does **NOT** read `config.example` from the repo — that's only a
> template. Editing it has no effect until you copy it into place. If your
> config changes seem to "do nothing", this is why:
> ```sh
> mkdir -p ~/.config/table-notes && cp config.example ~/.config/table-notes/config
> ```

With no config file present, the app uses its built-in defaults.

**`cell-padding`** sets the space between a cell's edge and its text — left/right
in spaces, top/bottom in blank lines. It's **CSS-style**: a single number applies
to all sides, or give a bracketed list (clockwise from top, like CSS `padding`):

```ini
cell-padding = 2             # all four sides
cell-padding = [1, 4]        # 1 top & bottom, 4 left & right
cell-padding = [1, 4, 2]     # 1 top, 4 left & right, 2 bottom
cell-padding = [1, 4, 2, 6]  # top, right, bottom, left
```

A row's height is `top + bottom + content lines`, so large vertical values make
tall rows. Default is `2` on all sides.

Colours are **pure 24-bit hex** (`#rrggbb`), applied as true colour on terminals
that support redefinable colours; `default` keeps the terminal's own colour.
Configurable surfaces: `sheet-background`, `font-colour`,
`column-header-background`/`-font-colour`, `line-number-background`/`-font-colour`,
`highlighted-cell-background`/`-font-colour`/`-bold`,
`status-bar-background`/`-font-colour`, plus `column-separator`(hidden|shown),
`column-separator-char`, `column-separator-colour`. Layout keys: `cell-padding`,
`default-col-width`. (`font`/`font-size` are accepted but terminal-owned, so
ignored.)

NORMAL-mode keys are **rebindable** via a `[keymap]` section in the config
(`action = key`, e.g. `edit = e`, `right = n`, `col-wider = ctrl-l`). See
[`config.example`](config.example) for the full list of actions and key syntax.

See [`config.example`](config.example) for a fully documented default config
(all properties, the key map, available commands, and the colours used). Copy it:

```sh
mkdir -p ~/.config/table-notes
cp config.example ~/.config/table-notes/config
```

See `A/` for the human source-of-truth spec and `B/` for the derived spec and
session history.
