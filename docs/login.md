# The login screen

greetd + tuigreet in place of plasmalogin (its greeter is a whole
KWin + Plasma, ~65 MB as root). tuigreet is a text greeter on tty1;
greetd does the PAM login and starts River through your login shell, so
`~/.zprofile` (the keymap) is read as before. plasmalogin stays
installed; going back is one command.

The files are in `contrib/greetd/`:

- `config.toml`: `/etc/greetd/config.toml`, tuigreet with River as the
  default command (F3 picks another session and remembers it).
- `pam-greetd`: `/etc/pam.d/greetd`, the package's stack plus
  plasmalogin's `pam_kwallet5` lines, so the wallet opens at login
  (`gh`'s token for `git push`; `~/.config/river/init` runs
  `pam_kwallet_init`). They need `force_run`: greetd's session isn't
  marked graphical yet when PAM opens it, and pam_kwallet5 skips it
  otherwise.
- `ctui-wm-login-shell`: `/usr/local/bin/`, runs a session through the
  login shell.
- `setup`: does the steps below (run as root).

## Steps

Keep a way back: a text login on tty2 (ctrl+alt+F2, your user, then
sudo) works whatever the display manager does.

```sh
sudo contrib/greetd/setup install   # packages + files, nothing enabled
sudo contrib/greetd/setup test      # a test greeter on tty5
```

Switching to tty5 and back takes river's outputs away and every zone
with them; ctui-wm starts them again once you're back (terminal-zone
tabs are lost: see [troubleshooting](troubleshooting.md#zones-gone-or-stuck-switching-to-a-text-console-a-hang)).
Builds before the watchdog hung the whole desktop there.

On tty5 (ctrl+alt+F5) log in: instead of River the test runs a check
shell that prints the keymap, the kwallet variable and the session type
(it doesn't start a second River next to the running one). `exit`
returns to the greeter. Then:

```sh
sudo contrib/greetd/setup untest
sudo contrib/greetd/setup switch    # greetd from the next boot
```

`switch` only changes what starts at boot; the running session stays.
`contrib/greetd/setup status` shows which one is enabled.

## Going back

```sh
sudo contrib/greetd/setup revert    # plasmalogin from the next boot
```

From a broken login screen: ctrl+alt+F2, log in, `sudo
contrib/greetd/setup revert` (or `sudo systemctl disable greetd; sudo
systemctl enable plasmalogin`) and reboot.

## The look

tuigreet's options go on its command line in `config.toml`
(`tuigreet --help`; `--theme`, `--greeting`, `--width`, ...). Try them
in any terminal without greetd: `tuigreet --mock --no-config ...` fakes
the login.

The colours are your kitty theme's. tuigreet draws on the text console,
whose 16 colours are plain VGA ones (a pitch-black background), so
greetd starts it through `ctui-wm-greeter`, which first loads
`/etc/greetd/palette` into the console: kitty's `color0`..`color15`,
with its background as colour 0 and its foreground as colour 7.
`--theme` then picks from those by name (`red` is kitty's `color1`,
`white` its `color15`, and so on). `setup install` writes the palette
from your kitty config; after changing kitty's theme, run

```sh
sudo contrib/greetd/setup palette   # used from the next logout
```

and adjust `--theme` in `/etc/greetd/config.toml` if the new theme's
colours sit in other slots. In a kitty with the same theme, `tuigreet
--mock --no-config --theme '...'` shows what the greeter will look like.
