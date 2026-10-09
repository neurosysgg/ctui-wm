# tools/globals: moving globals into a state struct

Made for session 183's "globals to a minimum" (HISTORY.md: the method,
what it caught). Dev-time only; nothing builds or runs them.

## Refactoring (run from the repo root; `make compile_commands.json` first)

- `uithread.py SPEC.json [--dry]` -- libclang over the TUs in the spec:
  each mapped global (`"map": {"g_x": "field"}`, `"*field"` for a pointer
  field, `"*"` for the struct itself) rewritten as `ui->field`; `TYPE *ui`
  added first to every function that reaches the state (a fixed point over
  the call graph), the argument at every call, a printf attribute's numbers
  moved. Functions whose address is taken are callbacks: they keep their
  signature and get `TYPE *ui = EXPR;` (`"cb": {"fn": "EXPR"}`; else `ctx`
  or `self->widget_data` by their parameters, else `TODO_UI`). `"thread"`
  names callbacks whose pointer type you give `ui` by hand (then they're
  threaded too); `"roots"` the functions that make the state. `--dry`
  prints the plan: the callbacks with where they find ui, direct calls of
  callbacks (check their ctx argument), the definitions. The struct itself
  is written by hand first (it must compile before the run).
- `cleanup.py SPEC.json` -- the mapped globals' externs and definitions
  removed (an initializer's values belong in a `ui_init()`: look at them
  before).
- `voidclean.py FILES...` -- `(void)x;` dropped right after a
  `TYPE *ui = ...x...;` that now uses x.
- `count.sh DIR` -- mutable data per object under DIR (objdump: .data /
  .bss, not .data.rel.ro; function-local statics included).

Not handled, by hand: static initializers, function-local statics (and
that a static was zeroed), a widget whose data changes type, a struct
`memset` that now covers fields you added, `sizeof` of what became a
pointer.

## Checking (compare/)

Each `compare/APP.sh OUTDIR BINARY` runs one app through scripted keys
and the mouse under `ctui/tools/pty_harness.py` (the `-kitty` ones in a
headless sway with kitty, screenshots as PPM: `../ppm2png.py` to look),
one fresh scratch state per case; run it on HEAD's binary (a worktree)
and the new one, then `diff -r` the two OUTDIRs. `SCRATCH` names the
scratch dir; `compare/fixtures.sh` makes what they need there (and starts
two local HTTP servers). Scratch dirs are in RAM here: remove them after.
Plugins come from the checkout (`CTUI_WM_PLUGIN_PATH`), so a worktree's
binary sees the same ones.
