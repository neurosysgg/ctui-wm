# ctui-wm: Streaming Mode

Goal: detect when the screen is actively being captured/streamed and let ctui-wm react (e.g. suppress notifications/OSD, hide sensitive widgets, switch panel theme, etc.) — without relying on fragile process-name sniffing.

Two complementary signal sources: a general-purpose one (catches anything using the portal) and an OBS-specific one (catches OBS internals the portal doesn't expose).

---

## 1. General case: XDG Desktop Portal (DBus)

This is the standard mechanism — it's how KDE implements "Do Not Disturb while screen sharing." Any app doing screen capture (OBS via portal capture, Discord screenshare, browser screen-share, etc.) opens a session through:

- `org.freedesktop.portal.ScreenCast` — the actual capture session
- `org.freedesktop.portal.Inhibit` / Wayland `idle-inhibit-unstable-v1` — set while actively streaming/recording to stop the screen sleeping; a stronger "is this actually live" signal than "is the app open"

Since ctui-wm sits on river rather than owning the compositor, the portal backend in play is whatever provides `org.freedesktop.portal.Desktop` for a wlroots compositor — almost certainly **xdg-desktop-portal-wlr**.

### Implementation sketch

- Connect to the **session bus** and watch for `ScreenCast` session objects being created/destroyed (or their `PipeWireStreamAdded` / session close signals).
- Alternative/simpler: watch the idle-inhibit manager — count active inhibitors. Coarser (any inhibitor triggers it, not just capture), but trivial to implement and often "good enough."
- In C: `libdbus` or `sd-bus` (systemd's DBus lib, lighter to integrate) for the watch; hook the resulting state into ctui-wm's existing event loop as another source.
- Practical output: a boolean "capture active" state ctui-wm can subscribe widgets/panels to, same shape as existing OSD/tray state.

### Pros / cons

- ✅ Works for *anything* using the portal, not just OBS
- ✅ Distinguishes "app open" from "actually capturing"
- ✅ No polling, no pgrep hacks
- ⚠️ Depends on xdg-desktop-portal-wlr being the active portal backend and correctly wired up
- ⚠️ Only sees portal-based capture — apps capturing outside the portal (rare on Wayland, more common if something falls back to X11/XWayland capture) won't show up here

---

## 2. OBS-specific: obs-websocket

For finer-grained control (recording vs. streaming, scene changes, stream start/stop specifically — as opposed to "something is capturing the screen"), use OBS's built-in WebSocket API (`obs-websocket`, bundled since OBS 28).

### What it gives you beyond the portal signal

- Distinguish **recording** vs **streaming** vs **virtual cam**
- Scene/source change events
- Explicit stream-start / stream-stop events (not just "capture session open")
- Could drive scene-aware behavior in ctui-wm (e.g. different panel state per OBS scene)

### Implementation sketch

- OBS exposes a local WebSocket server (default `localhost:4455`), JSON-RPC-ish protocol, auth via handshake.
- Small `obsctl` component: a thin C (or even shell-out-to-a-tiny-daemon) client that connects, subscribes to the relevant events (`RecordStateChanged`, `StreamStateChanged`, `CurrentProgramSceneChanged`), and forwards state into the same event bus the DBus/portal watcher feeds.
- Optional but not required — OBS not running just means this source stays silent; the portal watcher still catches OBS's actual screen grab regardless.

### Pros / cons

- ✅ Precise, OBS-native events — no guessing
- ✅ Only real way to get "which scene" / recording-vs-streaming granularity
- ⚠️ OBS-only — doesn't help for Discord screenshare, browser capture, etc.
- ⚠️ Requires OBS's websocket server enabled (on by default in recent versions, but worth checking/enforcing in setup)

---

## Suggested architecture

Both feed the same internal "streaming/capture state" bus in ctui-wm, as two independent sources:

```
xdg-desktop-portal watcher (DBus/sd-bus)  ─┐
                                            ├─▶ ctui-wm capture-state bus ─▶ subscribers (OSD, panels, notifications, theme)
obsctl (obs-websocket client)            ──┘
```

- Portal watcher = coarse but universal "something is capturing" boolean.
- obsctl = optional richer OBS-specific state layered on top, for scene-aware or recording-vs-streaming-aware behavior.
- Neither is required for the other to work — the portal watcher alone gives a functional "streaming mode" toggle; obsctl is the enhancement.

## Open questions / next steps

- Decide: idle-inhibit-count heuristic (simpler) vs. actual ScreenCast session tracking (more precise) for the portal watcher's first cut
- Confirm xdg-desktop-portal-wlr is what's actually running the portal backend in the current setup
- Pick sd-bus vs. libdbus for the DBus integration, consistent with whatever ctui/ctui-wm already links against (if anything)
- obs-websocket auth handling (password from OBS config vs. none, since it's localhost-only)
