# remote/ — ctui-remote's pages

The phone's side of the remote control ([docs/remote.md](../docs/remote.md)):
a [Phpanta](https://github.com/neurosysgg/phpanta) app that `ctui-remote`
runs as `php-cgi`, as you, for a device whose client certificate it pinned.
The pages are drawn by the server only; the script fetches them again as
phpanta's fragments (`X-Requested-With`) and swaps what changed, at the
pace a page's `<main data-poll>` asks for. Assets are linked by content
(`Asset.php`: `/assets/js/v-XXXXXXXX/...`, immutable at ctui-remote).
It talks to the running supervisor over its hub
(`$XDG_RUNTIME_DIR/ctui-wm/hub.sock`, one JSON object per line), the way the
widgets do: a read says hello as a widget role (`windows`, `media`,
`volume`) and takes the snapshot, a press sends one command.

```
autoload.php            the framework, then CtuiRemote\ -> src/CtuiRemote/, then the app
public/index.php        the front controller (ctui-remote's `root` is public/)
public/assets/css/      the stylesheet, hand-written, no build
public/assets/js/       remote.js: the page follows the desktop (fetches its fragment,
                        swaps the cards that changed; presses sent from it), no build
src/CtuiRemote/
  Remote.php            the app: routes, the page shell
  Hub.php               the hub client
  Desktop/Desktop.php   the allowlist: everything the phone can see and do
  Desktop/*.php         the snapshots as types, the actions as enums
  Controller/           the two pages, and a press (a POST, a 303 back)
  View/                 the pages
  IconShelf.php         icons copied into public/icons/ for ctui-remote to serve
tools/setup.php         makes data/ (session.key, logs/); index.php runs it
test/                   PHPUnit, against a fake hub
phpanta/                the framework (git submodule)
```

What the phone may do is `Desktop`'s methods and nothing else; a new one is
a user call (server_remote_control.md "Open"). Phpanta's rules apply
(`phpanta/CLAUDE.md`): views are node trees, never strings; visible text is a
`RemoteText` case in English and German; every address a `RemotePath`.

## Tests

```sh
cd remote
composer install        # once: PHPUnit into vendor/ (dev only, ignored)
vendor/bin/phpunit
```

They run the app in-process (`Phpanta\Test\TestRequest`) against
`test/FakeHub.php`, a forked child on a scratch hub socket that answers with
canned snapshots and records the commands it gets: what each page shows, the
command each press sends, that nothing off the list reaches the hub, that a
press without the page's token is refused.

Live, end to end: a headless sway, a supervisor on a private bus with a
`"remote"` object (`tools/certs` for the PKI), and curl as the phone
(`--cert`, a cookie jar, the `_csrf` from the page); docs/remote.md's setup.
