# ctui-web

ctui-web shows web pages in the terminal, in reader mode (the article,
without the site around it), and is the site searches' command line:
adding, removing, importing and checking the sites the
[launcher](launcher.md#site-searches) searches (`gh ctui`, `? query`).
Searching a site that has an API shows its results as a list, and the
wikis (Wikipedia, ArchWiki, Wiktionary) are read in it article by
article.

**v1** (2026-10-03): an opinionated mid-90s browser in the look --
Netscape Navigator 2-3 as the model -- with today's CSS where cells can
follow it (flex, grid, `calc()`), pictures, frames and iframes, forms
with cookies and POST, local files, a home page of your own, bookmarks
(cascading folders, imported from Firefox / Zen) and the dev console.
Pages are read, not run -- except the sites you let run their own
scripts (asked once per site) and, when you say so each time, the SCP
wiki's authors' own frames (below, "Scripts").

The other apps showing HTML draw it the same way, through one shared
page view (`src/webview/webview.h`): [ctui-mail](mail.md)'s mails (remote
content only once you say so), [ctui-feeds](feeds.md)' items and the
pages they link, [ctui-git](git.md)'s READMEs and cards. What ctui-web
learns, they have on the next build.

## Reading a page

```sh
ctui-web https://lwn.net/Articles/1000000/   # that page
ctui-web archlinux.org/news                  # https:// is added
ctui-web open gh river                       # words: a site search (here GitHub's)
ctui-web open terminal colours               # ... the default site's (`? ...`)
ctui-web                                     # the home page
ctui-web notes.html                          # a file here (or ~/x, /x, ./x)
```

**Local files**: a path (`/x`, `~/x`, `./x`, `../x`; a bare name on the
command line when the file is there) or a `file://` URL opens a file of
yours: HTML, a `.css` (its source), markdown, other text as it is; a
folder shows as an "Index of" page (folders first, dot files left out),
and File > Open File (ctrl+o) opens the shown file's folder, else the
one ctui-web started in. A local page's sheets, pictures and links
beside it come from the disk. A page from the net never reaches the
disk: its `file://` sheets and pictures aren't fetched, its links there
aren't followed (as browsers do).

At the top, back, forward and reload (stop while a page comes) and the
address; below, the page; at the bottom, the page's title, or where the
link under the pointer (else the selected one) goes -- its `title=`
first when it has one. With a `"look"` in
the config (the same as the zones'), all of it is drawn in it: the
buttons as the look draws them, the page on the look's sunken field,
headings and bullets in its accent (lightened until it reads on the
field), links as Netscape's pair -- blue, purple once followed (the
accent's purple when it is one) -- and the selected link as a
selection (in kitty: 95's dotted focus rectangle round it). Without one,
the app colours: links blue, followed ones magenta.

**The home page** (`about:home`, what ctui-web starts on and Home
goes to) is yours to make, the GeoCities way: plain HTML and CSS in
`~/.config/ctui-web/home.html`, drawn like any page (whole, reader mode
or not). Without one, ctui-web's own: a search, your bookmarks, the
pages you visited lately. `ctui-web home > ~/.config/ctui-web/home.html`
starts you from it, `ctui-web home --90s` from a 1997 one (marquee,
under-construction sign, hit counter, "best viewed in"; `about:home-90s`
shows it). Four made-up elements become the live parts, so the rest is
free-form:

| Element | Becomes |
| --- | --- |
| `<ctui-search [site=KEY] [size=N]>` | a drop-down of the site searches (the default one chosen, or KEY) and a field: Enter searches that site, as `KEY words` in the address bar does |
| `<ctui-bookmarks [folder="Name"]>` | your bookmarks as nested lists (one folder's alone) |
| `<ctui-recent [n=10]>` | the pages visited lately, newest first, with their site and how long ago |
| `<ctui-counter [digits=6]>` | a hit counter: every showing counts, a reload too (`~/.local/state/ctui-web/home-hits`) |

A stylesheet `<link>` and `<img>`s by a name beside home.html
(`href=home.css`, `src=me.gif`) are read from that folder and put in
the page (2 MB a file). Its links go from that folder too (a `<base>`
of it goes first, unless the page has its own): `links.html` opens the
page of yours beside it, a local file like any other -- link back to
`about:home` (not `home.html`, which would show as written). The recent pages are kept in `~/.local/state/ctui-web/recent`
(the last 100, with their titles; the visited file keeps none).

**Visited links**: every page shown (the address asked for and where it
led; a `#name` place in a page too) is kept in
`~/.local/state/ctui-web/visited` for 90 days, a line a visit, shared by
every ctui-web running; links to them are drawn as followed. The page's
own `:visited` rules don't count (its colours never reach links: the
pair is the look's), and `:link` matches every link -- what browsers do
for everything but colour.

**In kitty with a look** (and 75 columns or more) the window around the
page is a mid-90s browser's: a toolbar of labelled buttons with their
pictures -- Back, Forward, Reload, Home (the home page, below),
Stop -- pressed by letting go over them, a "Location:" field below
them, and the ctui-wm logo at the right, printing lines while a page
comes. The status bar's sunken panels: a key (broken for a plain
`http://` page), what is going on ("Contacting host", "Transferring
data from lwn.net... 45K of 120K", "Document: Done", or where the link
under the pointer goes), a progress bar over the page and its style
sheets (filling over and over when the server doesn't say how big
they are), and the keys. Over a link the pointer is a hand.

Above the toolbar, **the menu bar**: File (Open Location, Open File, Open in
Browser, Quit), Edit (Copy Address), View (Reload, Stop Loading, Reader
Mode, Document Source -- the page's bytes as text, coloured the way
Firefox's view-source does it: tags, attribute names and values,
comments, entities, a `<style>`'s CSS and a `style="..."`'s, a
`<script>`'s JavaScript (keywords, strings, regular expressions,
numbers, comments); `href=` / `src=` values and a stylesheet's `url()` /
`@import` are links you can follow; a stylesheet opened shows that
way too -- and the Dev Console), Go (Back, Forward, Home, then the pages back and forward, newest
first, the one shown marked: one chosen goes there in one step),
Bookmarks (Add Bookmark, then yours) and Help (the keys, About). F10 or
alt + a title's letter opens one, the arrows move, an item's underlined
letter or Enter chooses; with the mouse as in 95 (press a title, let go
over an item). Without a look (or outside kitty) the same keys open them
too: the menu bar shows over the toolbar's row while one is open, the
drop-down in box drawing. The bookmarks are a file in Netscape's own format,
`~/.local/share/ctui-web/bookmarks.html`: an export from Firefox (or any
browser) put there is read as it is, folders and all -- a folder in the
Bookmarks menu (`▸` at its right) opens as a submenu beside it, as in
Windows 95, a folder in that one beside it again (the pointer resting on
one, a click, Right or Enter; Left or Esc closes one) -- and is written
back with them.

**A page's own menus**: a list the page's CSS hides until the pointer
is over what it's in (`.nav li:hover > ul {display: block}` -- LWN's
"Content ▶", most CSS-only drop-down menus) drops down from the link
before it as one of these menus: Enter on that link, or a click, opens
it; an item follows its link. `ctui-web dump URL --all --frames` lists
the menus a page has.

**Resizing** the window re-wraps the page at once. When the size has
stayed put for a quarter second, the page is also restyled for it: its
CSS's `@media` breakpoints and `vw` / `vh` see the new size (the SCP
wiki's sidebar moves beside the article when the window gets wide), in
ctui-mail, ctui-feeds and ctui-git's pages too.

**Pages that hide parts of themselves** show them as their scripts
would, with no script run:
- **The SCP wiki's widgets** (Wikidot): a collapsible ("+ Show log",
  "Open Document") and a tab view ("Iteration 1 · Iteration 2") are Tab
  stops, in reader mode too. Enter or a click unfolds or folds the block,
  or shows that tab's panel. Reader mode takes a tab view whole, with its
  tab bar, not only the panel showing.
- **CSS-only tabs and drawers** (`:target`): the element a URL's `#name`
  points at is styled as the page says. Opening `page#two`, or following
  a `#two` link on a page whose CSS uses `:target`, shows that panel, and
  back goes to the one before.
- A **slide-in menu** parked off the side of the page (`left: -25rem`) is
  left out. A sidebar a page places in the margin its article leaves for
  it (the SCP wiki's, wide) sits beside the article, as in a browser.
- An **app** (a page that is only a mount point and scripts: Spotify,
  Discord, Bluesky, Instagram) shows what its metadata says it is: its
  name, by whom, a line about it, and that it builds itself with
  JavaScript. The status bar says "an app: it needs JavaScript".

**Forms** work (whole page, `r`): a page's text fields, check boxes,
radio buttons, drop-downs and buttons are stops for Tab like its links
(in the page's `tabindex=` order: `-1` skipped, positive ones first;
the status bar says what each does), and so are a `<details>`'
summary and the label of a check box. Enter or a click on one uses it:
a check box ticks, a radio button is chosen (the others of its group
not), a summary opens or closes its section, a drop-down shows its
choices as a menu (the one shown marked), Reset puts the form back. A
text field is typed into where it is on the page: with the focus on it
(Tab, a click, Enter) what you type goes into it, ahead of ctui-web's
own letter keys -- Enter sets it, Tab (or ↑ ↓) keeps it and goes on to
the next stop, a click elsewhere keeps it, Esc leaves it as it was and
takes the focus off it (the keys are ctui-web's again); like a browser,
Enter sends the form when it has a submit button or the field is the
only one to type in. (A field inside a frame is typed into in the
Location field instead, its label in place of "Location:".) A
form sent by GET opens the page its fields make an address of
(`?q=tea+cake`, back goes to the form as it came); one sent by POST (a
sign-in, a comment) sends its fields -- urlencoded, or as
`multipart/form-data` / `text/plain` when its `enctype` says (a file
input goes empty: there's no picking a file) -- and shows the reply, the
form left on the back stack; a redirect after it (the page a sign-in
leads to) is fetched by GET, but a 307 / 308 sends the same POST on to
where it points (never from https to plain http). Over https to a site already decided about
(cookies, below) it goes at once; else a box asks first: about cookies,
when the site isn't decided yet (a sign-in needs them), and with 90s
Netscape's "Security Information" when it goes over plain http (what's
typed, a password too, can be read on the way). What you've done to a page is kept while it's shown, and its
CSS sees it: a menu shown by a hidden check box (`#nav:checked ~ ul`,
a label as its handle) opens and closes. With a look, the selected control has 95's dotted
rectangle round its label (a lone radio button or check box round
itself). Reader mode leaves forms out; other apps showing HTML (mails,
READMEs) don't make links of them.

**Saved logins** come from a browser's profile, read live, once you
say which: `ctui-web passwords zen` (or `firefox`, or a profile's
folder; `off` stops it; without a word it says what's set). The
setting is `~/.config/ctui-web/passwords.json`. A page with a login
form whose site has saved logins says so in the status line once
(`2 saved logins for github.com: p fills one`). `p` (Edit > Fill Saved
Login) fills the user name and the password into the form as if typed
(the page hears its input and change events), with a menu under the
password field when there's more than one; nothing is sent, Enter
does that. A login is offered where Firefox would: the page's own site
(scheme, host and port), an http login on the same host's https page
too (never the other way), and only for a form sending to the site it
was saved for. Not filled: a form sent by GET (the password would end
up in its address), a frame from another site than the page's. The
password field shows dots, typed into as well. The browser's primary
password, if it has one, is asked for once per run. The profile is
never written (the browser saves and syncs logins), its logins.json is
read again when the browser replaces it, and NSS (through the moz
plugin) is loaded only once a login form shows up.

**Cookies** are asked for, site by site. A site (`github.com`;
`bbc.co.uk`; `alice.github.io`) keeps none until you say: what it tries
to set is dropped, and the status line says so once (`github.com wants
cookies: K decides`). `K` (Edit > Cookies for This Site...) shows what
the shown page's site may do and how many it holds, and changes it:
**Keep signed in** (its cookies in memory and written to
`~/.local/state/ctui-web/cookies.txt`, Netscape's format, yours alone:
0600 -- session cookies too, so a sign-in lasts), **This session**
(in memory, gone when ctui-web closes), **Never** (dropped, not asked
about again), **Sign out** (its cookies dropped now, the decision kept).
Allowing one fetches the page again so it can set them. Sending a POST
form to an undecided site asks the same. Only the site you're on gets
its cookies: the page and its own sheets and pictures carry them, and a
page in frames counts as the top page's site -- another site's request
(a CDN, a tracker's pixel, a frame from elsewhere) never carries one nor
keeps what it sets. A request that carried a cookie (or took one) isn't
answered from the disk cache nor kept in it: what you see signed in
isn't on disk. The decisions are `~/.local/state/ctui-web/cookie-sites`,
a line each (`keep github.com`, `allow lobste.rs`, `never example.com`),
yours to edit while ctui-web is closed. **Sites** (`S`, Edit > Sites...)
lists every site ctui-web holds something about -- its cookie decision,
how many it holds and until when, its scripts' decision (below), whether
the filter lists are off for it (`trusted`, F; `a list's` when a
subscribed list says so) -- the shown page's site picked, its cookies
under it (name, domain, path, expiry or `session`, `Secure` /
`HttpOnly`; the picked one's value on the line below). `k` / `a` / `n`
/ `?` decide its cookies (keep, this session, never, ask again), `j`
steps its scripts through allow / never / ask, `f` trusts it or not,
`Del` signs it out (all its cookies), or, with Tab in the cookies, removes
the one picked; `/` narrows the list to the sites holding what you type.
A change to the shown page's site fetches it again when the window
closes (Esc). A page's scripts (below) see its
site's cookies as `document.cookie`, never the `HttpOnly` ones, and can't
make or replace those; `Secure` ones go over https only, `__Host-` /
`__Secure-` names are held to their rules, and a cookie with a control
character in it is refused. A "site" is worked out without the public
suffix list (none is installed to read): the last two labels, three under
a country's second level (`co.uk`, `com.au`) and under hosts that give
each user a name (`github.io`, `pages.dev`, `netlify.app`, ...).

**Pictures**, there too: a page's images (PNG, JPEG, GIF and WebP --
animated ones play: kitty runs their frames itself, up to 200 of them
--, SVG, `data:` ones too; not AVIF yet) come with it
and are drawn in the page the way a 90s browser on a 256-colour screen
showed them: on the 216 web colours, dithered, clear or not (no soft
edges), smaller ones scaled up by whole pixels. A picture takes the
cells its size says in kitty's own cells (a 320 px wide one 32 columns
of 10 px: as big on screen as in a browser; the page's `width=` /
`height=` or CSS's `width` / `height`, else its own), no wider than its
column; one up to three lines high (an icon, a badge, an 88x31 button)
sits in its line, the text on its bottom row, a taller one on lines of
its own. CSS's `object-fit` counts: `cover` cuts the picture's middle to
the box's shape, `contain` / `scale-down` show all of it with room
round it (`fill`, the default, stretches it). An inline `<svg>` -- an
icon in a button, GitHub's octicons -- is a picture too (its `<title>`
the text without a look; one without a title is left out there, and
in reader mode, which drops icons with the rest of the page's chrome).
A button's icon is part of the button. Markdown's `![alt](src)` (a
README's badges) are pictures like an `<img>`. While it comes, or when it
can't (missing, a format it doesn't read), it's a sunken box with a
broken picture's icon and its alt text -- the box its size when the
page says it, else just the text's. The page is laid out again as each
one comes, where you are kept. A 1-pixel spacer takes no room. They go
through the cache like the page; `plugins/img.so` decodes them (PNG,
JPEG, GIF, WebP), loaded only then, and `plugins/svg.so` (librsvg) an
SVG, loaded only once a page has one. Elsewhere (no look, not kitty) a picture is its alt text in
brackets as before.

**Reader mode** (on; `r` switches): the page's content only -- its
`<article>` if it has exactly one, else `<main>`, else the block holding
the most paragraph text (with the blocks beside it that score close) --
without navigation, sidebars, footers, forms and buttons, share bars and
comment sections. The page's title comes first when the content has no
heading of its own. `r` shows the whole page from the same copy, no
fetch. Images show as their description (`[a cat]`) where pictures
aren't drawn.

Links are followed inside ctui-web: relative ones against where the page
came from after redirects (and its `<base>`), `#name` ones scroll there
(an HTML `id`, a markdown heading's GitHub name). Each page keeps its
place (the first line shown, the selected link): back and forward put
you where you were, from the copy kept of the last pages, no fetch.
What isn't a page (a PDF, an image, `mailto:`) opens outside with `o`.
Pages go through the same cache as feeds (`~/.cache/ctui-wm/web`): one
that is still fresh opens without the net. Markdown and plain text are
shown as such (a README's `.md` by its type or name).

**The page's own styles** count where a terminal can follow them: the
page's `<style>`s, the sheets it links to (`<link rel=stylesheet>`) and
those they `@import`, and `style="..."` attributes, cascaded the way a browser does (selectors, specificity,
`!important`, inheritance, `var()`, CSS nesting, `@media` / `@supports`).
What the page hides stays hidden -- `display: none`, `visibility`, and the
ways pages hide text from the eye but not from screen readers ("Skip to
content", "Opens in a new tab"): off-screen, clipped to nothing, 1 px,
`opacity: 0`; generated text (`::before` / `::after`) shows, `<q>`'s
quotes too (“outer ‘inner’”, or the page's `quotes`), and counters
(`counter-reset` / `-increment` / `-set`, `counter()` / `counters()`:
numbered headings, "1.2.3" lists); bold,
italic, underline, strike-through, small (dim) and big (bold) text, upper
/ lower case, centred and right-aligned text, kept white space and list
markers (`list-style: none`
navigation lists without bullets, a list's items laid out in a row as one
line) follow the page.

**Your own styles**: every `*.css` in `~/.config/ctui-web/styles/`
(`$XDG_CONFIG_HOME/ctui-web/styles`), in name order, comes after the
page's sheets as if it were the page's own (Stylus's way): a rule of
yours beats the page's of the same specificity, `!important` beats the
page's plain ones. A file applies everywhere except inside
`@-moz-document` blocks, which hold only where they say -- the form
userstyles.world and Stylus export, so one pasted in works as it is:
`domain("github.com")` (the host or under it), `url-prefix("https://x/")`,
`url("the whole address")`, `regexp("...")` (a JavaScript regexp the
whole address matches; what POSIX's can't say -- lookaheads, `\b` --
leaves its block out), several comma separated. A page's own sheets
ignore `@-moz-document`, as Firefox does. A frame is judged by its own
address. A file changed, added or removed counts from the next page
shown; one over 1 MB is left out, an `@import` in one isn't followed. F12's
Styles names them (`your style: dark.css`). `U` (Edit > Style for This
Site...) opens the shown site's own file -- `github.com.css`, made with
an empty `@-moz-document domain("github.com")` block the first time;
`local.css` for local pages -- in `$VISUAL` / `$EDITOR` (vi without one)
right in this terminal, and restyles the page when the editor quits. `u`
(View > Your Styles) turns them all off and on again, to compare (for
this run only).

**The page's layout** comes through in cells, 8 px a column and 16 px a
line (less than three quarters of one counts as none): padding and
margins as columns at the sides (two of padding and four of margin at
most -- columns are dear), borders as lines (all four sides a box,
rounded with `border-radius`; a left border alone a bar), `width` /
`max-width` (`margin: auto` centring the box), list indents by the
page's padding and margin. Flex rows put their items side by side at
the widths they want: wrapped onto more rows with `flex-wrap`, the room
left given to the growing ones (`flex: 1`) or spread out by
`justify-content`, `gap`, `order`, `align-items`; too wide, the narrow
ones keep theirs and the rest share, and when not even their words fit,
they go one under another. Floats, grids and inline blocks are laid out
one under another for now (a float's width and percentages outside a
flex row aren't kept). Form controls' borders are their brackets.

With a look, in kitty, the page's form controls are the look's own,
drawn under their text: buttons raised, text fields and drop-downs
sunken, check boxes, radio buttons. So is everything the text draws in
box drawing, the way a mid-90s browser drew it: a rule is an etched
groove (a rule the page styles a flat line), a code block sits on a
sunken field, a table is raised round its cells, each cell sunken (a
`border-collapse: collapse` table a flat line between cells), GitHub's
alerts (NOTE, TIP, IMPORTANT, WARNING, CAUTION) are message boxes with
95's information, warning and error icons. A bordered box takes its
border's style: `inset` / `outset` sunken or raised, `groove` /
`ridge` etched, `double`, `dashed`, `dotted`, `solid` a line in the
page's dim ink, 2 px from a 2 px border; rounded corners are square. A
thing bordered all round whose text is one line -- a badge, a tag, a
bordered "Sign in", a one-line notice -- is that line in its frame, one
line high instead of three lines of box drawing; a badge in a sentence
gets the look's etched frame too (without a look it's plain text there).
Without a look the box drawing says the style where it can: `═` for
double, `┄` dashed, `┈` dotted.

Where the look draws all that, more of the page's CSS counts. Its
**backgrounds** are panels in the look's colours: a grey one (or a dark
one) 95's grey face, a light grey halfway to it, a coloured one -- even a
pale one, GitHub's light blue -- a faint tint of that hue in the theme's
colour, the page's own paper inside another panel again; a table cell's
`bgcolor=` its sunken cell's colour (Hacker News' bar, a grid of
coloured cells); a highlighted phrase or a badge its cells' colour.
A **`box-shadow`** raises the box (a card), an `inset` one sinks it. A
**`<fieldset>`** is 95's group box, a groove with its `<legend>` over the
top edge. A **border's colour** says its hue (a red error box), in the
text tier's box drawing too. **Vertical margins and padding** count: the
lines between blocks are the page's margins (the larger of two that
meet, two lines for a wide one, none for `margin: 0`; one where it says
nothing), padding of a few px sits in a drawn edge's own row, a wide one
takes a line more. A border's sides keep their own styles and colours
(a callout's blue left edge, a dotted bottom). An **`outline`** round a
box without a border is drawn as its border. None of it changes the
text tier's layout.
`ctui-web dump URL --frames` lays a page out as the look does and lists
what is drawn under the text.

**`<blink>`** (and `text-decoration: blink`) blinks, every other half
second, and a **`<marquee>`** scrolls its text through the width, a
column every 125 ms (`direction=right`, `behavior=alternate` too) --
with or without a look.

**Colours** stay the look's (or the terminal's): the page is drawn on its
paper with its text colour, and the page's own colours only say what they
mean in them. Text in a colour (red, orange or yellow, green, cyan, blue,
purple) is drawn in the theme's colour of that hue -- an error in red,
syntax-highlighted code coloured as the theme colours it; a grey fainter
than the page's text is dimmed (dates, captions, a program's output); the
page's own text colour (the one most of its text has) and greys as dark
as it are plain text. Links, headings and bullets keep the look's colours
whatever the page says; backgrounds count to judge what's faint (and,
with a look, as panels: above).
Colours come from CSS (names, `#hex`, `rgb()`, `hsl()`, `hwb()`,
`oklab()`, `oklch()`, `light-dark()`) and from mails' `<font color>`,
`bgcolor=` and `<body text>`. `ctui-web dump URL --color` shows them in a
shell.

`@media` sees the
terminal as a screen of 8 x 16 px cells: 80 columns are 640 px, the
narrow side of most sites' layouts -- their phone layout, which suits a
terminal. Reader mode keeps the page's styles for its content.

The linked sheets are fetched once the page is there, through the same
cache: it shows at once and is laid out again, your place kept, when the
last of them comes (a sheet that doesn't come within 10 s is left out).
The last 64 sheets (12 MB) stay in memory, so a site's next page and
going back are styled straight away; ctrl+r fetches them again too. A
sheet's `@import`s (relative to it, their media and `supports()`
honoured) come the same way and cascade before it.

A picture with an image map (`<img usemap>`: Wikipedia's timelines,
its clickable diagrams) has the map's places as links on a line under
it, `map: Windows 1.0 · Windows 2.0 · ...`, the way Lynx listed them.

A page made of frames (`<frameset>`, as Java's API docs still are) is
shown as Netscape showed it: each frame a page of its own in a pane, side
by side or one above another as the page sizes them, a line between.
Each pane scrolls on its own; the one with the keys has its lines in the
accent (`w` / `W` or a click moves them). A link aimed at a frame
(`target=`, or the page's `<base target>`) opens in that pane; `_top`,
`_blank` and names no pane has replace the whole frameset. Back and
forward go through the frames' steps in order, wherever they were, then
through the pages before the frameset.

An `<iframe>` (a guestbook, a counter, a news box) is, in kitty with a
look, a sunken box its `width` x `height` in the page (300 x 150 px
unsaid) with the page it names drawn in it, scrolling with the page
round it. `w` / `W` or a click give it the keys (the status line says
"in the frame: ..."; `w` again goes on to the next, then back to the
page): it scrolls on its own, its links open in it, those aimed at
`_top`, `_blank` or another name in the whole window. One that comes
back empty or fails -- players, maps, ads, the JavaScript ones -- is its
link line, `[embedded: ...]`, as are those past the first eight, an
iframe's own iframes, and all of them without the look. An iframe of a
page from the net never shows a file of yours. A Wikidot `[[html]]`
block's box is as long as its page (what Wikidot's own script does in a
browser): it doesn't scroll inside, the page round it does.

**Scripts** (web v2 set 4, js-subset j1): a page's JavaScript runs only
where you've said so.

- **Ordinary pages: asked once per site.** The first page of a site that
  has scripts of its own asks: *Always*, *This time* (until ctui-web
  quits), *Never* or *Not now* (asked again next time). Always and Never
  are kept in `~/.local/state/ctui-web/script-sites` (`allow
  python.org`, `never example.com`; an `off` line: nothing asked, nothing
  run), edited by hand or with `ctui-web scripts` (`ctui-web scripts`
  lists, `scripts allow|never|forget SITE`, `scripts off|ask`). A page
  shown as "an app" isn't asked about. Only the page's inline scripts
  and its own site's files run (`static.example.org` for `example.org`);
  another site's (an analytics or ad service) is refused and the
  console says so -- that's the tracker list. The exception: the
  well-known libraries at the big CDNs -- jQuery (and jQuery UI,
  Migrate), Bootstrap, Popper, Underscore, Lodash at code.jquery.com,
  cdnjs, Google's, jsDelivr and unpkg -- are fetched as the page's own
  (no cookies, no Referer, as for any other site). A script whose
  `integrity=` hash (sha256 / sha384 / sha512) doesn't match what came
  isn't run. Scripts a script puts in (`createElement("script")`: how
  MediaWiki loads its modules on Wikipedia and ArchWiki) are judged the
  same way and run when they come; one from `innerHTML` never runs, as
  in a browser. Past 2 MB of linked scripts a page the rest aren't run
  either (an app's megabytes). A frame runs its scripts only when it's
  the top page's own site.
- **Filters** (uBlock Origin's network rules, a subset): what a site
  runs as its own analytics passes "another site's is refused" --
  `analytics.python.org` on docs.python.org, a `/js/plausible.js` --
  so a filter list refuses those too -- and everything else a page
  fetches: its pictures, sheets and frames, linked scripts and the
  scripts' requests, each kept from being fetched at all. The status
  line counts them (`— 3 blocked (F12)`), F12's Network lists each as
  `blk` with the rule that did it. A page itself that a rule names
  (a host's own, `||tracker.example^`, or one saying `$document`) isn't
  fetched either: a page saying so, with the rule, takes its place at
  its address, and its **Go there anyway** link fetches it this once
  (Backspace goes back; gone back to again, it's asked about again), or
  **Trust this site**. A trusted site -- `F` on any of its pages, or
  Edit > Filters Off for This Site; an `@@||site^$document` line in your
  file, uBlock Origin's way -- gets nothing blocked, hidden, cleaned or
  stood in for (the status line: "filters off here (F)"); `F` again
  turns them on. **Redirects** are judged before they're followed: one
  to a blocked address stops there -- a page gets the blocked page at
  that address, saying which address sent it there; a picture, sheet or
  script request is blocked in the Network beside the one that
  redirected --, and each hop's tracking parameters come off too. A
  frame is judged as its top page's request (blocked, cleaned).
  **Blocked pictures and frames** show as such: a picture with a size
  as a quiet box at it (a frame, sparse hatching, a "no" mark; one
  without a size keeps its alt text), a frame as a line naming its host
  (and the rule) with **Load it this once**.
  The lists: uBlock Origin's defaults, subscribed (uBlock filters and
  uBlock Privacy -- their `!#include` files in, their `!#if` blocks for
  other browsers left out --, EasyList, EasyPrivacy, Peter Lowe's), a
  built-in list (`ctui-web filters builtin`: analytics hosts and the
  endpoints of Plausible, Matomo, Umami, Google's, Cloudflare's beacon)
  and yours in
  `~/.local/state/ctui-web/filters`: `||host.example^` (a host and those
  under it), `/path/part` (anywhere in an address; `*` any run, `^` a
  separator), `|https://...` (it starts so), `/regex/` (JavaScript's;
  one with lookarounds, `\b` or backreferences is left out), `@@` before
  an exception, plain hosts and hosts-file lines. uBlock Origin's
  options: the types (`script`, `xhr`, `image`, `stylesheet`,
  `subdocument`, `ping`, `media`, `font`, `websocket`, `object`,
  `document`, `popup`, `other`, `all`; `~` before one: all but it),
  `1p` / `3p`, `strict1p` / `strict3p` (by host), `domain=a.example|
  ~b.example|google.*`, `to=` / `denyallow=` (the address's host),
  `match-case`, `important` (over exceptions), `badfilter`. A rule
  without types is for everything but the page itself -- unless it's
  only a host (`||host.example^`, a hosts-file line). **Tracking
  parameters** come off an address before it's fetched -- the site
  never sees them, nor does the history --: `$removeparam=fbclid` (a
  name), `=/^utm_/` (a regex on `name=value`), none (all of them),
  `@@...$removeparam[=name]` keeps them; the built-in list takes off
  utm_*, fbclid, gclid, msclkid and their kind, the console says what
  went. **Stand-ins**: a blocked script or script request with a
  `$redirect=` (or a `$redirect-rule=` where another rule blocks it)
  gets uBlock Origin's named stand-in instead -- `noop.js`, `noop.txt`,
  `noop.json`, scripts standing in for Google Analytics, Tag Manager,
  AdSense, Publisher Tag and comScore (a page calling `ga()` or
  `googletag.cmd.push()` goes on) --, marked "a stand-in" in the
  Network; a picture or frame with one stays blocked (its own stand-in,
  above). A rule with an option not known is left out. **Element
  hiding** (uBlock Origin's `##` rules): `example.com##.ad-box` hides
  what the selector names on that site (`~site` excluded, `google.*`
  for every Google), `##.ad-box` on every page (one starting with a
  class or an id only where the page has it), `#@#` an exception,
  `@@||site^$generichide` (or `specifichide`, `elemhide`) turns them
  off on a site. They come as one sheet after the page's -- the user's,
  so `display: none !important` wins over the page's own `!important`
  -- named "the filter lists' element hiding" in F12's Styles. uBlock
  Origin's own kinds (`#?#` and `:has-text()` and the like, `##+js()`
  scriptlets, `##^` HTML filtering) and a selector that could break out
  of its rule are left out. Lists of 100 000 rules are fine (EasyList,
  EasyPrivacy and uBlock Origin's own: ~40 ms to read, ~14 MB, a few
  microseconds an address). The subscribed lists are fetched at
  ctui-web's start once they're due (each says how long it keeps: its
  `! Expires:`, 4 days if it doesn't), in the background -- what comes
  next is judged by them --, and kept in
  `~/.local/state/ctui-web/lists.d/` (the last copy stays when the net
  can't be reached). `ctui-web filters lists` shows them (rules, age,
  when they're due), `filters subscribe URL` / `unsubscribe URL|N`
  change them (`~/.local/state/ctui-web/lists`, one address a line;
  without it, the defaults), `filters update [--all]` fetches those due
  now. `ctui-web filters` says what's held,
  `filters test URL [PAGE] [TYPE]` which rule blocks an address, and
  `filters default off|on` turns the built-in list off (a `! default:
  off` line in your file).
- **A page whose scripts run is shown whole** (not in reader mode, which
  shows a part of it): `r` stops them and shows the page in reader mode,
  `r` again lets them run again on the whole page. The status bar says
  how many ran and were refused once they have.
- **The SCP wiki's authors' frames** (an `[[html]]` block: its document
  on the wiki's `wdfiles.com` host, in a frame of the page or opened
  from its link line) are asked about **each time**: *Run* or *Not
  now*. A script such a frame links to runs when it's the wiki's own
  file (`SITE.wdfiles.com`, `SITE.wikidot.com`); Wikidot's own
  frame-height script is skipped.

What they get, on quickjs-ng (`plugins/qjs.so`, loaded the first time):
the page's tree to read and change (what they change shows at once),
events -- a click or a key reaches their listeners, capturing ones
first, then up to the window, and they may cancel what it would do;
the pointer moving is `mouseover` / `mouseout`, `mouseenter` /
`mouseleave` and `mousemove`, and `:hover` matches in `querySelector()`
and `matches()`
(`ctrlKey` / `shiftKey` / `altKey`, `keyCode`, where a click was in px:
a cell is 8 x 16) -- timers on a clock of their own, `alert()` /
`confirm()` / `prompt()` as boxes the script waits on, `window.open` and
`location` setters opening the page once they're done, `document.write()`
while loading. **The network**: `fetch()` and `XMLHttpRequest` to the
page's own site only (another's: a network error, said in the console),
with the site's cookies when it may keep them, the replies' headers
(not their Set-Cookie ones); a synchronous `XMLHttpRequest` holds
ctui-web until it's answered (10 s at most, as a browser's tab does);
`URL`, `URLSearchParams`, `FormData` (sent as multipart, a `Blob` /
`File` of text as a file part), `AbortController`;
`navigator.sendBeacon` is dropped. **What pages see of you**: a
Firefox on Linux, one of a crowd -- the User-Agent (`Mozilla/5.0 (X11;
Linux x86_64; rv:157.0) Gecko/20100101 Firefox/157.0`, on ctui-web's
requests only: the other apps' say `ctui-wm`), `Accept-Language:
en-US,en;q=0.5`, `navigator` the same; a 1920 x 1080 screen (or the next
common size the window wouldn't fit in); the window's size in 100 px
steps (`innerWidth`, `matchMedia()`, `ResizeObserver`; the page's own
`@media` rules see it whole, for the layout); your real time zone. `form.submit()` sends a POST form
too (its own site's only), asked about as yours is.
`history.pushState()` / `replaceState()` change the address (shown,
reloaded, what links resolve against) without loading; Back goes
through those entries first (the page hears `popstate`), then leaves
the page. An element with `tabindex="0"` (or more) is a Tab stop of its
own unless there's a link or a field inside it. `matchMedia()` and `innerWidth` are what `@media`
sees (80 columns are 640 px), told again when the terminal resizes;
`getComputedStyle()` answers what the terminal honours (`display`,
`visibility`, colours, weight); sizes are rough: nothing for an element
not shown, a block as wide as the window, a line 16 px high
(`offsetWidth`, `getClientRects()`: jQuery's `:visible`).
`document.implementation.createHTMLDocument()`, `DOMParser`, a
`<style>`'s `sheet.insertRule()`, `performance.now()` are there. `MutationObserver` reports real changes,
`IntersectionObserver` says everything is in view at once (lazy pictures
load), `ResizeObserver` says the viewport's width. `navigator.clipboard
.writeText()` and `execCommand("copy")` copy only while your click or
key is heard. Not there, so pages' feature tests fall back: canvas,
audio and video, workers, WebAssembly, WebSockets, shadow DOM (custom
elements are kept, never made). Each script's run has a second at most
(an endless loop is stopped, the next script still runs); errors and
`console.log` go to the dev console, which also says what the engine
holds once the page has loaded (~0.3-0.8 MB a page); `localStorage`
lasts the session (by site). `ctui-web dump --scripts URL` shows a page
once its scripts ran (as if allowed, nothing kept), its console, the
requests they made and what the filter lists blocked (each with its
rule; pictures aren't fetched there).

| Key | |
| --- | --- |
| Tab / Shift+Tab | the next / previous link or form control (a click selects one too) |
| Enter | follow the selected link (a form's control: use it) |
| ⌫ / Alt+← | back (the mouse's back button too) |
| Alt+→ | forward (the mouse's forward button too) |
| ↑ ↓ / j k, PgUp PgDn, Space, Home End | scroll (the wheel too) |
| r | reader mode on / off |
| w / W | a page in frames: the next / previous frame; with iframes, the next / previous one, then the page (a click in one too) |
| o | open the selected link (else the page) in your browser |
| y | copy the selected link (else the page's URL) |
| ctrl+o | a folder's index: the shown file's, else the one ctui-web started in |
| ctrl+l / g / F6 | the address bar: a URL, a host (`lwn.net`), a file's path (`~/x.html`), `KEY words` for a site search, other words for the default site's (Enter goes, Esc back) |
| ctrl+r / F5 | fetch the page again (past the cache) |
| s or / | find elements by a CSS selector (below) |
| n / N | the next / previous one found |
| t / F12 | the dev console under the page (below) |
| Esc | stop a page coming; else close the console, then clear what's marked |
| ctrl+d | bookmark the page |
| K | the site's cookies: keep signed in, this session, never, sign out |
| F | the filter lists off for the site (trusted: nothing blocked, hidden or cleaned on its pages) and on again |
| S | the Sites window: every site's cookies, scripts and filters, its cookies looked at and removed (above) |
| U | the site's own style in your editor (above) |
| u | your own styles off / on |
| p | a saved login filled into the page's login form (`ctui-web passwords zen` first) |
| ctrl+t | a new tab: the home page, the address bar waiting |
| ctrl+w | close the tab (the last one stays) |
| ctrl+PgDn / ctrl+PgUp | the next / previous tab (the wheel over the tabs' row too) |
| alt+1 .. alt+8, alt+9 | the first eight tabs, the last one |
| middle click, ctrl+click | the link in a new tab, behind |
| right click | a link's menu (open it, in a new tab, behind, copy its address, bookmark it); elsewhere on the page Back, Forward, Reload, View Source |
| F10, alt+f / e / v / g / b / w / h | the menus |
| q | quit |

### Tabs

Each tab is a page of its own -- its history, where it's scrolled, its
pictures, its scripts -- and one is shown. With two or more, a row
under the toolbar shows them: Windows 95's property-sheet tabs where
controls are drawn (the shown one raised, open to the page), else a row
of titles with the shown one in the selection's colours. A click shows
one, a middle click closes it, one held and dragged along the row moves
there. Window lists them too (numbered, a dot on
the shown one), as Netscape's Window menu listed its windows; File has
New Tab and Close Tab.

A link with `target="_blank"` opens in a new tab, shown; one aimed at a
window name (`target="news"`) opens a tab of that name the first time
and goes on in it after. A page's `window.open()` opens a tab too, but
only while a click or key of yours is being heard -- else it's a pop-up,
refused, and the dev console says so. A tab that isn't shown goes on
loading; its scripts wait (their timers fire once it's shown again),
and its frames and iframes stay as they are -- a frame's Back history,
an iframe's scripts. At most 32 tabs.

A right click on a link opens Netscape's link menu: Open Link, Open in
New Tab, Open in Background Tab, Copy Link Address, Bookmark This Link
(its `title=`, else its address). Anywhere else on the page the menu
has Back, Forward, Reload and View Source.

The tabs open are reopened at the next start, in their order, the one
shown last shown again: each tab's page and its history both ways (50
pages each way), each page where it was scrolled. Only the addresses are
kept, so a tab's page is fetched again the first time it's shown (until
then its tab shows the title it had). `ctui-web URL` reopens them too,
the URL in a new tab after them. They're in
`~/.local/state/ctui-web/tabs`, written whenever they change (looked at
every two seconds, and at the end); with two ctui-webs running, the last
to write wins.

## Looking inside a page

`s` asks for a CSS selector and marks what it picks out: `h2`, `.note`,
`a[href$=".pdf"]`, `table tr:nth-child(2n)`, `li:has(> a)`,
`article p:first-of-type`. The first match from where you are is marked
(its text in the selection's colours) and scrolled to; `n` / `N` go
through the rest, the status line says which of how many, and whether a
match shows on the page at all (a hidden one is still found). Esc clears
the mark. One extension for finding things: `:contains(text)` matches the
elements whose text holds text (any case): `p:contains(wayland)`,
`td:contains(2008)`.

The selectors are CSS's own, the same engine the page's styles go
through: type, `*`, `#id`, `.class`, `[attr]` with `=` `~=` `|=` `^=`
`$=` `*=` (and ` i`), the combinators (space, `>`, `+`, `~`), `:root`
`:empty` `:first-child` `:last-child` `:only-child`, `:nth-child(an+b
[of S])`, `:nth-last-child`, the `-of-type` ones, `:not()` `:is()`
`:where()` `:has()`, `:link` `:checked` `:disabled` `:enabled`
`:required` `:optional` `:lang()` `:open` `:target`, and `:hover`
`:focus` `:focus-within` where the pointer and the selected link are.
`:visited`, `:active` and the like are understood and never match.

**Hover**: the page's own `:hover` and `:focus` rules follow the pointer
and the selected link -- a link's colour, an underline, a row lit --
restyling the page only when a rule can change what it shows (moving
over plain text costs nothing). A rule that shows what was hidden
(`display`, `visibility`, `opacity`) stays a drop-down menu (above)
rather than text pushed aside under the pointer, and a page that takes
longer than 40 ms to restyle (GitHub's 0.4 s) doesn't follow the pointer
at all: its scripts still hear it.

`t` (or F12, View > Dev Console) opens the **dev console** under the
page, the way Firefox docks it; `d`, or the switch at the right end of
its tab row (◫), puts it at the page's right instead (the whole width in
a narrow terminal), and back (⬓). Four tabs -- `1` to `4`, or a click on
one: **Elements**, the page's element tree (below); **Styles**,
why the tree's cursor's element looks as it does: its `style=`, the
page's rules that match it from the strongest down (the selector,
where its sheet came from, its declarations; rules that need the
pointer marked "on hover"), then what came of them (display, colours,
font, margins and padding, width); **Network**, what the page asked for
-- the document, its sheets, its pictures, its scripts' --, each with its
status, kind, size and time (or `cache`), or `blk` and the filter rule
that kept it from being fetched (`b`: only those): Enter shows one, `y`
copies its URL;
**Console**, what went wrong (a sheet or picture missing, not what it
says, one that couldn't be decoded; the page itself failing).

The **element tree**: every element as `tag#id.class.class`, text as
`"text"`, folded the way a browser's inspector folds it (the top, body,
and single children open). What doesn't show on the page is dim; what the
selector found has a ◆. The element under the cursor is marked on the
page and scrolled to as you move.

| Key (tree) | |
| --- | --- |
| ↑ ↓ / j k, PgUp PgDn, Home End | move (the wheel too; a click picks a row, a second click folds it) |
| → / l, ← / h | open / close (opening an open one goes to its first child, closing a closed one to its parent) |
| Enter / Space | open or close |
| y | copy a selector that picks out this element alone (`#content > ul:nth-child(5) > li:nth-child(2)`) |
| x | the finder opened with that selector: Enter finds it, or edit it to find its likes |
| e | edit the element's start tag (`<div id="x" class="a b">`): attributes added, changed, taken away; its name stays |
| T | edit a text (a text row's, or an element's with no elements in it: a `<style>`'s CSS too, as written) |
| Del | take the element (or text) out of the page |
| 1-4 | the console's tabs |
| d | the console under the page / at its right |
| Tab | the keys to the page and back (the console stays) |
| t / F12 / Esc | close the console |

In reader mode the tree is the content's (what reader mode keeps); `r`
for the whole page's.

A **click on the page** while the console is open makes the element
under it the tree's cursor (opened down to it), as Firefox's picker
does; the click still does what it does (a link is followed).

**Editing** (`e`, `T`, Del) changes the page as it's shown, the way
Firefox's inspector does: the page is styled and laid out again from
its changed tree (no fetch, no parse), the tree keeping its place and
what's open. The edits stay while the page is shown the same way --
a sheet arriving late parses it again and makes them again, in order --
and go with another page, reader mode switched, or a reload (`ctrl+r`
brings the page back as it came).

### From a shell

```sh
ctui-web query 'h2 a' https://lwn.net/            # each match's text, a line each
ctui-web query 'a' page.html --attr=href           # an attribute (those that have it)
ctui-web query 'table.infobox' URL --html          # its HTML as written
ctui-web query 'li:nth-child(2)' URL --path        # a selector for each alone
ctui-web query main URL --tree                     # its element tree, indented
ctui-web query 'p:contains(rust)' URL --count      # how many
ctui-web query '.nav ul' URL --why                 # the Styles tab for each match
curl -s URL | ctui-web query 'h1'                   # stdin without a URL or file
ctui-web dump URL [--all] [--width=100]            # the page as text, as shown (reader mode unless --all)
ctui-web dump URL --no-css                         # the same without its linked sheets (to compare)
ctui-web dump URL --color                          # with the page's colours, as the terminal's (above)
ctui-web dump URL --all --frames                   # laid out as with a look, what's drawn under the text listed
ctui-web dump URL --source --color                 # the source, coloured as View > Document Source
```

`query` exits 0 when something matched, 1 when nothing did, 2 on a
mistake in the selector (said on stderr).

## Results and wikis

```sh
ctui-web open gh ctui          # GitHub's repositories for "ctui", as a list
ctui-web open aw river         # ArchWiki's hits; Enter reads an article
ctui-web https://en.wikipedia.org/wiki/Wayland   # an article, from the wiki
```

A search of a site that says how to get its results (below) shows them
as a page of their own: each result's title as a link, where it goes
small beneath it, its description, then a line of details (stars,
votes, version, ...). Tab through them, Enter opens one in ctui-web, `o`
in your browser; with nothing selected, `o` opens the site's own results
page -- the address bar shows that page's URL, as for any page, and
back and forward work the same.

A **wiki** is read through its API instead of its pages: its search
lists the hits with their snippets (the words found in bold) and a
"Did you mean" when it has one; an article comes without the wiki's
menus and edit links, its links to other articles stay in ctui-web,
`#sections` scroll. An article URL opens that way however you get to it
(a link, the address bar, `ctui-web URL`).

Shipped with results: GitHub (`gh`), MDN (`mdn`), crates.io (`crates`),
npm (`npm`), Hacker News (`hn`), Arch packages (`ap`), AUR (`aur`), Open
Library (`ol`); wikis: Wikipedia (`w`, `wde`), ArchWiki (`aw`),
Wiktionary (`wt`). The general searches (DuckDuckGo, Google, ...) have
no API open to programs: their results page is fetched as a page, and
most of them turn it away -- `o` opens them in the browser. The
launcher always opens a search in the browser.

### Results of your own

An entry in `~/.config/ctui-wm/sites.json` can say where its results
come from, as the shipped ones do:

```jsonc
"gh": { "name": "GitHub", "url": "https://github.com/search?q={q}",
        "results": {
          "url": "https://api.github.com/search/repositories?q={q}",
          "list": "items",                 // where the array of results is
          "title": "full_name",            // each result's fields ...
          "link": ["html_url", "https://github.com/{full_name}"],
          "text": "description",
          "extra": ["language", "★ {stargazers_count}"] } },
"mw": { "name": "Some wiki", "url": "https://wiki.example/index.php?search={q}",
        "wiki": { "api": "https://wiki.example/api.php",
                  "page": "https://wiki.example/wiki/{t}" } }
```

A field is a path into a result (`package.links.npm`, `tags.0`; a list
is joined with commas) or a template of them (`★ {stars}`), which is
left out when one of its values is missing. `link` may list several:
the first that gives one counts, and only `http(s)` links are kept.
`"html": true` says `text` is HTML (a snippet with its highlights).
A `"results"` without `"list"` is a plainer results page, shown as a
page. An entry with a `"feed"` (OpenSearch's results feed, which `sites
add` finds when a site has one) lists that feed's items.

## Site searches

```sh
ctui-web sites                      # the sites: keys, name, (yours), (? default)
ctui-web search aw river            # the URL `aw river` opens; `?` for the default
ctui-web sites add github.com       # a site's own search, found from its page
ctui-web sites add docs.rs rs       # ... under a key you pick
ctui-web sites add 'https://x.org/s?q={q}' x "X"   # one by hand
ctui-web sites remove yt            # gone from the launcher
ctui-web sites default g            # `? query` searches Google
ctui-web sites import zen           # the searches you added in Zen
ctui-web sites import firefox [PROFILE_DIR]
ctui-web sites import bangs bang.js gh aw w        # these DuckDuckGo bangs
ctui-web sites check [KEY...]       # each site searched for "test"
```

Every change goes into `~/.config/ctui-wm/sites.json` (its folder made
if needed), edited in place: your comments and layout stay, the old
file is kept as `sites.json.bak`. The next launcher popup sees it; no
reload.

## Adding a site

`sites add PAGE` fetches the page (`https://` is added when you leave it
out) and looks in its head for the search the site advertises to
browsers: `<link rel="search" type="application/opensearchdescription+xml">`,
an OpenSearch description. From that it takes the site's name, its
results URL, the charset it wants and, when it has them, its
suggestions and results-feed URLs. A description's own URL works too.

The key is the name's first word in lower case (`ArchWiki (en)` ->
`archwiki`). If a site already has that key (shipped or yours), nothing
is written and it says so: give a key of your own as the second word.
Given a key, an entry of yours under it is replaced.

A site that advertises nothing (DuckDuckGo, example.org, many small
sites) you add by hand: a URL with `{q}` where the query goes (a
browser keyword's `%s` works too), a key and optionally a name.

Some sites answer a program differently from a browser: Stack Overflow
refuses the page fetch (403), so its search can't be discovered, and
`sites check` shows crates.io failing some of the time for the same
reason. The shipped entries for both are right; in the browser they
open fine.

## Importing

**Bookmarks and history**: `ctui-web import zen` (or `firefox`, or
either with a profile folder) reads the profile the browser opens
(`~/.config/zen`, `~/.mozilla/firefox`) and brings in:

- its bookmarks as one folder of yours, "From Zen" (its Bookmarks
  Toolbar, Menu, Other and Mobile folders in it, as they are; separators
  and smart folders left out); importing again refreshes that folder, your
  own bookmarks around it stay as they are;
- its last 90 days of history: those links shown as followed, and the
  newest 100 pages among the home page's recent ones (merged by time
  with ctui-web's own).

The browser may be running: its `places.sqlite` (and the log of its
newest changes) is copied into a scratch folder, read there (by the moz
plugin, SQLite, loaded only for this) and removed; the profile itself is
never written. Saved passwords aren't imported: `ctui-web passwords
zen` reads them live (Saved logins, above).

The searches you added are `sites import`'s (below):

- `sites import zen` / `sites import firefox` read every profile's
  `search.json.mozlz4` (`~/.config/zen/*/`, `~/.mozilla/firefox/*/`, or
  the profile folder you name) and take the search engines you added
  yourself -- the built-in ones (Google, Bing, ...) have no URL in that
  file. An engine's first alias is its key (`@gh` -> `gh`), its other
  aliases stay aliases; one without an alias gets its name's first
  word. Engines that search by POST are skipped. Bookmark keywords
  (a bookmark's URL with `%s`) aren't read.
- `sites import bangs FILE KEY...` takes the bangs you name from your copy of
  DuckDuckGo's bang list (`https://duckduckgo.com/bang.js`, a JSON
  array). Its licence isn't clear, so no copy ships and it isn't
  imported whole.

## Checking

`sites check` searches every site (or the keys named) for `test`, at
most one request a second per site, and prints `ok`, the HTTP status
of one that answered otherwise, or why it didn't answer. A template
gone stale shows as a 404; a site that turns programs away (403, 429)
isn't necessarily broken. The exit status is 1 if any didn't answer 2xx.
