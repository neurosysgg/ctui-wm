#!/usr/bin/env python3
"""A local site for trying ctui-web's CSS by hand: each page one feature,
every line saying whether it should show.

  tools/css_site.py [--port 8765] [--slow MS]

then `./ctui-web http://127.0.0.1:8765/` (`r` for the whole page: some
cases sit outside the article). Every request is logged here, so you see
which sheets are fetched, and when: another page of the site and going
back should fetch none (the page view keeps them), ctrl+r all again.

The convention on every page: a line starting "OK" should show, a line
starting "FAIL" should not -- if you can read a FAIL, that case is broken.
"KNOWN" lines are what isn't done yet (they show for now).
/import's log: imp/main.css, then what it imports (deep/two.css after
one.css, from imp/deep/), never print.css or late.css.

/signin tries cookies and POST forms (a sign-in over plain http: the
"Security Information" box, then the cookie choice; /account says who
you are from the cookie, its picture comes from localhost -- another
site, so its request must carry no cookie: the log shows every Cookie
header sent). /greet sets a cookie on a plain GET (the "wants to set
cookies: K" hint).

/slow.css answers after --slow ms (default 3000): /slow shows first
without it, then is laid out again when it comes -- scroll down before it
does and your place should stay. Everything is sent with Cache-Control:
no-cache, so editing this file and restarting it shows at once.
"""
import argparse
import http.server
import sys
import time

SLOW_MS = 3000


def page(title, body, head=""):
    return ("<!doctype html><html><head><meta charset=utf-8><title>%s</title>"
            "%s</head><body><nav><a href=\"/\">index</a> · "
            "<a href=\"/order\">order</a> · <a href=\"/skip\">skipped</a> · "
            "<a href=\"/base\">base</a> · <a href=\"/slow\">slow</a> · "
            "<a href=\"/again\">again</a> · <a href=\"/features\">"
            "features</a> · <a href=\"/import\">import</a> · "
            "<a href=\"/colors\">colors</a> · "
            "<a href=\"/boxes\">boxes</a> · "
            "<a href=\"/forms\">forms</a> · "
            "<a href=\"/chips\">chips</a> · "
            "<a href=\"/signin\">signin</a> · "
            "<a href=\"/reader\">reader</a></nav>"
            "<article><h1>%s</h1>%s</article></body></html>"
            % (title, head, title, body))


PAGES = {
    "/": page("CSS test site", """
<p>Each page tries one thing. A line starting <b>OK</b> should show; a line
starting <b>FAIL</b> should not. Watch this script's log for the sheets
fetched.</p>
<ul>
<li><a href="/order">order</a>: linked sheets and &lt;style&gt;s cascade in
the page's order</li>
<li><a href="/skip">skipped</a>: alternate, print, disabled, missing and
non-CSS sheets left out</li>
<li><a href="/base">base</a>: a sheet relative to &lt;base href&gt;, one
with a fragment, one absolute</li>
<li><a href="/slow">slow</a>: a sheet that comes late (the page is laid out
again, your place kept)</li>
<li><a href="/again">again</a>: the same sheets as /order: no fetch</li>
<li><a href="/features">features</a>: what the sheets can do in a
terminal</li>
<li><a href="/import">import</a>: @import, from a linked sheet and a
&lt;style&gt;, nested, with conditions</li>
<li><a href="/reader">reader</a>: reader mode keeps the sheets</li>
<li><a href="/boxes">boxes</a>: boxes in cells -- padding, borders,
widths, flex rows, list indents (each part says what it should look like)</li>
<li><a href="/colors">colors</a>: the page's colours in the theme's,
counters</li>
<li><a href="/forms">forms</a>: form controls, drawn in the look (in
kitty) under their text</li>
<li><a href="/chips">chips</a>: one-line bordered things (badges, tags, a
bordered link) as one line in a frame (in a look, in kitty)</li>
</ul>
<p class="hide-a">FAIL: /css/a.css (hides .hide-a) wasn't applied</p>
<p>OK: this page itself links /css/a.css.</p>
""", '<link rel=stylesheet href="/css/a.css">'),

    "/order": page("Order", """
<p class="hide-a">FAIL: a.css (first) wasn't applied</p>
<p class="by-style">OK: hidden by the &lt;style&gt;, shown again by
b.css after it</p>
<p class="by-sheet">OK: hidden by a.css, shown again by the &lt;style&gt;
after it</p>
<p class="last">FAIL: c.css comes last and hides this</p>
<p>OK: plain text</p>
""", '<link rel=stylesheet href="/css/a.css">'
         '<style>.by-style{display:none} .by-sheet{display:block}</style>'
         '<link rel=stylesheet href="/css/b.css">'
         '<link rel=stylesheet href="/css/c.css">'),

    "/skip": page("Skipped sheets", """
<p class="alt">OK: an alternate stylesheet (hides this) is not used</p>
<p class="print">OK: a media=print sheet (hides this) is not used</p>
<p class="dis">OK: a disabled sheet (hides this) is not used</p>
<p class="screen">FAIL: a media=screen sheet hides this</p>
<p class="narrow">FAIL: a media="(max-width: 2000px)" sheet hides this
(the terminal is narrower than 2000 px)</p>
<p class="wide">OK: a media="(min-width: 3000px)" sheet hides this</p>
<p class="hide-a">FAIL: a.css after the missing ones wasn't applied</p>
<p>OK: a missing sheet (404 with an HTML page) and one served as
text/html change nothing</p>
""", '<link rel="alternate stylesheet" href="/css/alt.css" title=x>'
         '<link rel=stylesheet media=print href="/css/print.css">'
         '<link rel=stylesheet href="/css/dis.css" disabled>'
         '<link rel=stylesheet media=screen href="/css/screen.css">'
         '<link rel=stylesheet media="(max-width: 2000px)" '
         'href="/css/narrow.css">'
         '<link rel=stylesheet media="(min-width: 3000px)" '
         'href="/css/wide.css">'
         '<link rel=stylesheet href="/css/missing.css">'
         '<link rel=stylesheet href="/notcss.css">'
         '<link rel=stylesheet href="/css/a.css">'),

    "/base": page("Base and URLs", """
<p class="hide-sub">FAIL: sub/s.css (relative to &lt;base href="/css/"&gt;)
wasn't applied</p>
<p class="hide-a">FAIL: a.css#frag (a fragment) wasn't applied</p>
<p class="hide-abs">FAIL: an absolute http://127.0.0.1 URL wasn't
applied</p>
<p>OK: the links on this page go through &lt;base&gt; too, so the nav
above points under /css/ (that's the page, not ctui-web)</p>
""", '<base href="/css/">'
         '<link rel=stylesheet href="sub/s.css">'
         '<link rel=stylesheet href="a.css#frag">'
         '<link rel=stylesheet href="http://127.0.0.1:{port}/css/abs.css">'),

    "/slow": page("A slow sheet", """
<p class="slow">FAIL (after a moment): slow.css hides this once it comes;
until then it shows</p>
<p>Scroll down now: when the sheet comes, the page is laid out again and
your place should stay where it is.</p>
""" + "".join("<p>OK: line %d of the long part%s</p>"
              % (i, ' <span class="slow">FAIL (after a moment)</span>'
                 if i % 10 == 0 else "") for i in range(1, 121)) + """
<p id="end">OK: the end</p>
""", '<link rel=stylesheet href="/slow.css">'),

    "/again": page("Again", """
<p>The same sheets as <a href="/order">/order</a>: the log here should show
this page and no sheet (they're kept), and it's styled at once.</p>
<p class="hide-a">FAIL: a.css wasn't applied</p>
<p class="last">FAIL: c.css wasn't applied</p>
""", '<link rel=stylesheet href="/css/a.css">'
         '<link rel=stylesheet href="/css/b.css">'
         '<link rel=stylesheet href="/css/c.css">'),

    "/features": page("Features", """
<p class="upper">ok: upper case by text-transform (should read OK)</p>
<p class="center">OK: centred</p>
<p class="right">OK: right-aligned</p>
<p class="gen">: generated text in front (should read "OK →: ...")</p>
<p class="bold">OK: bold from font-weight</p>
<p class="dim">OK: small text (dim)</p>
<p class="mono">OK: monospace = code</p>
<ul class="flat"><li>OK: a list</li><li>without bullets</li></ul>
<ol class="roman"><li>OK: roman numerals</li><li>two</li><li>three</li></ol>
<div class="nest"><p class="inner">FAIL: hidden by a nested rule</p></div>
<p class="var">FAIL: hidden through var(--gone)</p>
<p class="sr-only">FAIL: a screen-reader-only text (clipped to 1 px)</p>
<p class="off">FAIL: moved off screen (left: -9999px)</p>
<p class="gone-opacity">FAIL: opacity 0</p>
<div class="has-hide"><p class="x">FAIL: hidden by :has()</p></div>
<p class="imported">FAIL: hidden by imported.css (an @import)</p>
<p>OK: <q>quoted by the UA</q>, <q>outer <q>inner</q> pair</q></p>
<p class="guil">OK: <q>guillemets from quotes:</q></p>
<p class="noq">OK: <q>no quotes here (quotes: none)</q></p>
""", '<link rel=stylesheet href="/css/features.css">'),

    "/import": page("@import", """
<p class="one">FAIL: imp/one.css (imported by imp/main.css) hides this</p>
<p class="two">FAIL: imp/deep/two.css (imported by one.css, relative to
it) hides this</p>
<p class="over">OK: one.css hides this, main.css's own rule after its
@import shows it again</p>
<p class="cond">FAIL: imp/cond.css (screen and supports(display: grid))
hides this</p>
<p class="print">OK: an @import for print isn't followed</p>
<p class="late">OK: an @import after a rule doesn't count</p>
<p class="styled">FAIL: imp/style.css, imported by a &lt;style&gt;
(relative to the page), hides this</p>
<p class="loop">OK: imp/loop.css imports itself (cut, no endless fetch)
and shows this again</p>
""", '<link rel=stylesheet href="/imp/main.css">'
     '<style>@import "imp/style.css";</style>'),

    "/colors": page("Colours and counters", """
<p>Most of this page is in the site's own dark slate (#1f2328): that is
its text colour, so it reads as plain text. Each line below says what it
should look like.</p>
<p><span class="red">red: an error</span> · <span class="orange">yellow:
orange text</span> · <span class="green">green</span> · <span
class="teal">cyan: teal</span> · <span class="blue">blue</span> · <span
class="purple">magenta: purple</span></p>
<p><span class="muted">dim: a muted grey (dates, captions)</span> ·
<span class="dark">plain: a grey as dark as the text</span></p>
<p>Modern syntax: <span class="ok1">green: oklch()</span> · <span
class="ok2">red: hsl()</span> · <span class="ok3">blue: light-dark()</span>
· <span class="ok4">dim: rgb() at 40% alpha</span></p>
<p>Mail style: <font color="#cc0000">red: &lt;font color&gt;</font> ·
<font color="999999">dim: hex without '#'</font></p>
<p><a class="red" href="/">a red link: still the link colour</a></p>
<pre class="code"><span class="kw">def</span> <span class="fn">f</span>(x):
    <span class="cm"># dim: a comment</span>
    <span class="kw">return</span> <span class="st">"red: a string"</span></pre>
<h3 class="sec">should read "1. "</h3>
<h3 class="sec">should read "2. "</h3>
<ol class="outline"><li>should read "1 "<ol><li>should read "1.1 "</li>
<li>should read "1.2 "</li></ol></li><li>should read "2 "</li></ol>
<p class="reset">no number here (counter-reset: d 4); the two lines below
count down from it, one each, as letters:</p>
<p class="down">should read "C) "</p><p class="down">should read "B) "</p>
""", '<link rel=stylesheet href="/css/colors.css">'),

    "/boxes": page("Boxes in cells", """
<p>Each part says what it should look like.</p>
<ul class="navrow"><li><a href="/">Home</a></li><li><a href="/order">Order
</a></li><li><a href="/colors">Colours</a></li></ul>
<p>Above: three links side by side, two columns apart.</p>
<div class="between"><span>left, at the start</span><span>right, at the
end</span></div>
<div class="card"><h3>A card</h3><p>Should be in a rounded box, padded two
columns, centred, as wide as 300 px make (37 columns).</p></div>
<p class="note">Should have a bar on its left, the text a column from
it.</p>
<div class="tags"><span>tags</span><span>in small</span><span>boxes</span>
<span>side by side,</span><span>wrapping</span><span>onto</span><span>a
second row</span><span>when full</span></div>
<div class="cols"><div class="side">A sidebar, 20 columns, beside</div>
<div class="main"><p>the main column, which grows into what the sidebar
leaves; on a narrow terminal it shrinks, and when even its words don't
fit, the two go one under the other.</p></div></div>
<div class="toc"><ul><li><span class="n">1</span>A table of
contents<ul><li><span class="n">1.1</span>nested by margin-left: 2em
(four columns)</li></ul></li><li><span class="n">2</span>the numbers a
column from the text (their padding)</li></ul></div>
<h2 class="ruled">A heading with a bottom border: one rule, not two</h2>
<div class="halves"><div>a half</div><div>the other half: side by
side</div></div>
<div class="float">A float of 50%: full width here (floats aren't laid
side by side yet)</div>
""", '<link rel=stylesheet href="/css/boxes.css">'),

    "/forms": page("Form controls", """
<p>In a look, in kitty: each control drawn as the look's own, its text on
it; elsewhere in brackets. Each line says what it should show.</p>
<form action="/forms">
<p>A search: <input name=q placeholder="words to look for"> <button>Search</button></p>
<p>A field with text: <input value="rust async"> and a password:
<input type=password value="secret"></p>
<p>Buttons: <input type=submit value="Sign in"> <input type=reset>
<button disabled>Disabled</button> <input type=file></p>
<p>A drop-down: <select><option>first</option><option selected>the second
one</option></select> beside text</p>
<p>Check boxes: <input type=checkbox checked> checked, <input type=checkbox>
not, <input type=checkbox disabled> disabled</p>
<p>Radio buttons: <input type=radio name=r checked> on, <input type=radio
name=r> off</p>
<p>A text area: <textarea placeholder="a few lines"></textarea></p>
<p>Two buttons side by side: <button>One</button><button>Two</button></p>
<p>A button that wraps a card stays text:
<button><b>A heading inside a button</b> and a whole paragraph of text
below it, far longer than a label</button></p>
</form>
"""),

    "/chips": page("Chips", """
<p>In a look, in kitty: each bordered thing whose text is one line is that
one line in a frame (the look's etched edge); elsewhere three lines of box
drawing. Each part says what it should show.</p>
<div class="bar"><span class="logo">Site</span><a class="signin"
href="/">Sign in</a><a class="signup" href="/chips">Sign up</a></div>
<p>Above: "Site", then two bordered links in frames, one line high.</p>
<p>Badges: <span class="badge">v1.2.0</span> <span class="badge">MIT</span>
<span class="badge">build passing</span> in a sentence.</p>
<div class="tags"><span>c</span><span>terminal</span><span>kitty</span>
<span>wayland</span><span>window-manager</span></div>
<p>Above: five tags in frames side by side.</p>
<div class="notice">A one-line notice in a border across the page</div>
<div class="notice">A notice of two paragraphs stays a box:<p>its second
line under it</p></div>
<p>Above: a frame as wide as the page, then a box of box drawing.</p>
""", '<link rel=stylesheet href="/css/chips.css">'),

    "/reader": page("Reader mode", """
<p>Reader mode keeps only this article, but the page's sheets come along:
its hidden lines stay hidden. Press <b>r</b> to switch between reader mode
and the whole page; the same lines should hide either way.</p>
<p class="hide-a">FAIL: a.css wasn't applied (in reader mode too)</p>
<p class="by-style">OK: the &lt;style&gt; hides this and b.css after it
shows it again</p>
<p>A paragraph or two so reader mode has an article to pick: Lorem ipsum
dolor sit amet, consectetur adipiscing elit, sed do eiusmod tempor
incididunt ut labore et dolore magna aliqua, ut enim ad minim veniam.</p>
""", '<link rel=stylesheet href="/css/a.css">'
         '<style>.by-style{display:none}</style>'
         '<link rel=stylesheet href="/css/b.css">'),
}

SHEETS = {
    "/css/boxes.css":
        ".navrow{display:flex;gap:16px;list-style:none;padding:0}"
        ".between{display:flex;justify-content:space-between}"
        ".card{border:1px solid #d0d7de;border-radius:6px;padding:0 16px;"
        "max-width:300px;margin:16px auto}"
        ".note{border-left:4px solid #0969da;padding-left:8px}"
        ".tags{display:flex;flex-wrap:wrap;gap:4px 8px}"
        ".tags span{border:1px solid;border-radius:2em;padding:0 8px}"
        ".cols{display:flex;gap:16px} .side{flex:0 0 160px} .main{flex:1}"
        ".toc ul{list-style:none;margin:0;padding:0}"
        ".toc ul ul{margin-left:2em} .toc .n{padding-right:.5em}"
        ".ruled{border-bottom:1px solid #d0d7de}"
        ".halves{display:flex} .halves div{width:50%}"
        ".float{float:left;width:50%}",
    "/css/chips.css":
        ".bar{display:flex;gap:8px;align-items:center}"
        ".logo{font-weight:bold;flex-grow:1}"
        ".signin,.signup{border:1px solid #888;border-radius:6px;"
        "padding:3px 8px;text-decoration:none}"
        ".badge{border:1px solid #0a0;padding:0 6px;border-radius:2em}"
        ".tags{display:flex;flex-wrap:wrap;gap:4px 8px}"
        ".tags span{border:1px solid;border-radius:2em;padding:0 8px}"
        ".notice{border:1px solid #c90;padding:8px 12px}",
    "/css/colors.css":
        "body{color:#1f2328;background:#fff} .red{color:#cf222e}"
        ".orange{color:#e36209} .green{color:#1a7f37} .teal{color:#0a7d78}"
        ".blue{color:#0969da} .purple{color:#8250df} .muted{color:#6e7781}"
        ".dark{color:#333} .ok1{color:oklch(55% .15 145)}"
        ".ok2{color:hsl(0 80% 45%)} .ok3{color:light-dark(#0550ae,#80ccff)}"
        ".ok4{color:rgb(0 0 0 / 40%)} .code{background:#f6f8fa}"
        ".kw{color:#cf222e} .fn{color:#8250df} .cm{color:#6e7781}"
        ".st{color:#cf222e} body{counter-reset:sec}"
        ".sec::before{counter-increment:sec;content:counter(sec) '. '}"
        ".outline,.outline ol{counter-reset:o;list-style:none}"
        ".outline li::before{counter-increment:o;content:counters(o,'.') ' '}"
        ".reset{counter-reset:d 4} .down::before{counter-increment:d -1;"
        "content:counter(d,upper-alpha) ') '}",
    "/css/a.css": ".hide-a{display:none} .by-sheet{display:none}",
    "/css/b.css": ".by-style{display:block}",
    "/css/c.css": ".last{display:none}",
    "/css/alt.css": ".alt{display:none}",
    "/css/print.css": ".print{display:none}",
    "/css/dis.css": ".dis{display:none}",
    "/css/screen.css": ".screen{display:none}",
    "/css/narrow.css": ".narrow{display:none}",
    "/css/wide.css": ".wide{display:none}",
    "/css/sub/s.css": ".hide-sub{display:none}",
    "/css/abs.css": ".hide-abs{display:none}",
    "/css/imported.css": ".imported{display:none}",
    "/slow.css": ".slow{display:none}",
    "/imp/main.css": """@charset "utf-8";
@import url("one.css");
@import 'cond.css' layer(x) supports(display: grid) screen;
@import url(print.css) print;
@import "loop.css";
.over{display:block}
@import "late.css";
""",
    "/imp/one.css": '@import "deep/two.css"; .one,.over{display:none}',
    "/imp/deep/two.css": ".two{display:none}",
    "/imp/cond.css": ".cond{display:none}",
    "/imp/print.css": ".print{display:none}",
    "/imp/late.css": ".late{display:none}",
    "/imp/style.css": ".styled{display:none}",
    "/imp/loop.css": '@import "loop.css"; .loop{display:block}',
    "/css/features.css": """
@import url(imported.css);
:root{--gone:none}
.upper{text-transform:uppercase}
.center{text-align:center}
.right{text-align:right}
.gen::before{content:"OK \\2192"}
.bold{font-weight:bold}
.dim{font-size:11px}
.mono{font-family:ui-monospace,monospace}
.flat{list-style:none}
.roman{list-style-type:upper-roman}
.nest{& .inner{display:none}}
.var{display:var(--gone, block)}
.sr-only{position:absolute;width:1px;height:1px;overflow:hidden;
  clip:rect(0,0,0,0)}
.off{position:absolute;left:-9999px}
.gone-opacity{opacity:0}
.has-hide:has(> .x){display:none}
.guil{quotes:"\\AB" "\\BB"}
.noq{quotes:none}
""",
}


PAGES["/signin"] = page("Sign in", """
<p>A form sent by POST over plain http: ctui-web asks first (Security
Information), and about cookies for 127.0.0.1 if it isn't decided yet.</p>
<form method=post action="/signin?from=form">
<p>Name: <input name=user value="ada"></p>
<p>Password: <input type=password name=pass></p>
<p><input type=submit value="Sign in"></p></form>
<p>A multipart form, echoed back:</p>
<form method=post enctype=multipart/form-data action=/echo>
<p><input name=note value="a &quot;quoted&quot; note">
<input type=file name=doc> <button>Send</button></p></form>
""")

PAGES["/greet"] = page("Greet", """
<p>This page set a cookie (greet=hello) on a plain GET: an undecided site's
is dropped, and the status line says so once -- K decides.</p>
<p><a href="/account">account</a></p>
""")


def account(cookie, port):
    who = None
    for part in (cookie or "").split(";"):
        k, _, v = part.strip().partition("=")
        if k == "sid" and v:
            who = v
    body = ("<p>OK signed in as <b>%s</b> (the cookie came back).</p>"
            "<form method=post action=/signout><button>Sign out</button>"
            "</form>" % who if who else
            "<p>Not signed in: no cookie came. <a href=/signin>sign in</a>"
            "</p>")
    body += ("<p>A picture from another site (localhost): its request must "
             "carry no cookie.</p><img src=\"http://localhost:%d/pic.svg\" "
             "alt=\"another site's picture\">" % port)
    return page("Account", body)


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        sys.stderr.write("%s  %s\n" % (time.strftime("%H:%M:%S"),
                                        fmt % args))

    def send(self, code, ctype, body, extra=()):
        data = body.encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-cache")
        for k, v in extra:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(data)

    def cookie(self):
        c = self.headers.get("Cookie")
        if c:
            sys.stderr.write("          Cookie: %s  (%s %s)\n"
                             % (c, self.command, self.path))
        return c

    def do_POST(self):
        path = self.path.split("?")[0]
        n = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(n).decode("utf-8", "replace")
        self.cookie()
        sys.stderr.write("          body (%s): %r\n"
                         % (self.headers.get("Content-Type"), body))
        if path == "/signin":
            from urllib.parse import parse_qs
            user = parse_qs(body).get("user", [""])[0]
            self.send(303, "text/html", "", [
                ("Location", "/account"),
                ("Set-Cookie", "sid=%s; Path=/; HttpOnly; SameSite=Lax"
                 % (user or "nobody"))])
        elif path == "/signout":
            self.send(303, "text/html", "", [
                ("Location", "/account"),
                ("Set-Cookie", "sid=; Path=/; Max-Age=0")])
        elif path == "/echo":
            from html import escape
            self.send(200, "text/html; charset=utf-8", page(
                "Echo", "<p>Content-Type: %s</p><pre>%s</pre>"
                % (escape(self.headers.get("Content-Type") or ""),
                   escape(body))))
        else:
            self.send(404, "text/html", "<p>no such form</p>")

    def do_GET(self):
        path = self.path.split("?")[0].split("#")[0]
        port = self.server.server_address[1]
        cookie = self.cookie()
        if path == "/account":
            self.send(200, "text/html; charset=utf-8", account(cookie, port))
            return
        if path == "/greet":
            self.send(200, "text/html; charset=utf-8", PAGES[path],
                      [("Set-Cookie", "greet=hello; Path=/")])
            return
        if path == "/pic.svg":
            self.send(200, "image/svg+xml",
                      "<svg xmlns='http://www.w3.org/2000/svg' width='40' "
                      "height='20'><rect width='40' height='20' fill='teal'/>"
                      "</svg>", [("Set-Cookie", "third=party")])
            return
        if path == "/slow.css":
            time.sleep(SLOW_MS / 1000)
        if path in PAGES:
            self.send(200, "text/html; charset=utf-8",
                      PAGES[path].replace("{port}", str(port)))
        elif path in SHEETS:
            self.send(200, "text/css", SHEETS[path])
        elif path == "/notcss.css":
            self.send(200, "text/html", "<p>not a sheet</p>")
        else:
            self.send(404, "text/html",
                      "<html><body><p>.hide-a{display:block}</p></body></html>")


def main():
    global SLOW_MS
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--slow", type=int, default=3000, metavar="MS")
    a = ap.parse_args()
    SLOW_MS = a.slow
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", a.port), Handler)
    print("http://127.0.0.1:%d/  (ctrl+c stops)" % a.port, file=sys.stderr)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
