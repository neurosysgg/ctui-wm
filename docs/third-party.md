# Third-party code in ctui-wm

What's vendored here (source in the tree, built into our binaries) and
the licenses that come with it. System libraries we only link against
(mbedtls, zlib, freetype, PAM, PipeWire, SQLite, librsvg, ...) keep
their own packages' licenses and aren't listed here.

| Path | What | License | Built into |
| --- | --- | --- | --- |
| `ctui/` (submodule) | ctui, the TUI framework | MIT (`ctui/LICENSE`) | everything |
| `c-udsp/` (submodule) | c-µdsp, the visualizer's DSP | MIT (`c-udsp/LICENSE`) | `plugins/viz.so` |
| `c-serve/` (submodule) | c-serve, the HTTP/1.1 + TLS client and server | MIT (`c-serve/LICENSE`) | `plugins/net.so`, the apps that fetch (mail, feeds, git, web, qobuz), ctui-remote, `tools/mailsink`, the tests |
| `remote/phpanta/` (submodule) | phpanta, the PHP framework under ctui-remote's pages | MIT (`remote/phpanta/LICENSE`) | `remote/` (run by php-cgi, not compiled in) |
| `protocols/*.xml` | Wayland protocol descriptions (river's, wlroots', virtual-keyboard) | each file's own notice at its top (MIT-style) | generated glue in every binary that speaks them |
| `quickjs/` (submodule, quickjs-ng v0.17.0) | the JavaScript engine (web v2 set 4) | MIT (`quickjs/LICENSE`); its Unicode tables (`libunicode-table.h`) under the Unicode License V3 | `plugins/qjs.so` only |

Both quickjs-ng licenses are permissive and ask for one thing: their
copyright and permission notices go with every copy, source or binary.
In the tree that's `quickjs/LICENSE` and the notice at the top of
`quickjs/libunicode-table.h`; a binary build that ships `qjs.so` ships
those two notices beside it (`make install` puts them in
`share/doc/ctui-wm/`). Only the engine's own files are built
(`quickjs.c`, `libregexp.c`, `libunicode.c`, `dtoa.c` and their
headers, all MIT, the tables Unicode V3); its libc, REPL, compiler and
test runners aren't.

## Content that isn't code

The SCP wiki's pages, and the authors' `[[html]]` frames that set 4
runs, are CC BY-SA 3.0. ctui-web fetches and shows them for the reader
like any browser; we don't copy them into this repo. Tests use frames
of our own written to the same shape, not the wiki's (copying them
in would need their attribution and share-alike terms).

## Not built, only kept here

`contrib/kitty/` holds a patch to kitty and a PKGBUILD that builds kitty
with it. kitty is GPL-3.0, so the patch is GPL-3.0 too, as the PKGBUILD's
`license=` says. Nothing from kitty is built into ctui-wm.
`contrib/nvidia/egl-wayland2/` is a PKGBUILD for NVIDIA's egl-wayland2
(Apache-2.0): upstream at a pinned commit plus NVIDIA's own PR #56 as a
patch beside it (Apache-2.0 like the rest). It is optional, for NVIDIA
only.

ctui-wm itself is MIT (`LICENSE`).
