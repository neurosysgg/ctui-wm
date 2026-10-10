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

## Checking

The before/after screen comparison these were checked with moved to
`tools/screens.py` and `tools/screens/` (session 186): it builds HEAD
in a worktree, runs every app's scripted cases on both binaries and
diffs them.
