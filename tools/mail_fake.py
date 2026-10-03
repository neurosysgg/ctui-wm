#!/usr/bin/env python3
"""ctui-mail against nothing real (PLAN.md "ctui-mail"): a scratch
Thunderbird-shaped profile and a fake IMAP server to point it at.

  tools/mail_fake.py profile DIR --port N   prefs.js, logins.json and an NSS
                                            key4.db (empty primary password)
                                            whose one account is
                                            127.0.0.1:N, plain, a password;
                                            its SMTP server tools/mailsink's
                                            (--smtp-port 2525, --smtp-tls
                                            starttls|ssl|none; same user and
                                            password)
  tools/mail_fake.py serve --port N         the IMAP server: INBOX with a
                                            handful of made-up messages (HTML
                                            and plain alternatives, quotes,
                                            attachments, encoded words), Sent,
                                            Drafts, Trash, a nested folder;
                                            IDLE; SIGUSR1 delivers one more,
                                            SIGUSR2 expunges INBOX's third
                                            newest; APPEND keeps a mail;
                                            SEARCH evaluates its criteria
                                            (headers, body, flags, dates,
                                            sizes, NOT/OR, literals);
                                            MOVE, COPY, UIDPLUS (COPYUID,
                                            UID EXPUNGE), EXPUNGE;
                                            --inbox DIR delivers what
                                            tools/mailsink catches in DIR;
                                            --plain leaves out MOVE and
                                            UIDPLUS (the fallbacks)

Then: ./ctui-mail --profile=DIR (the reader), `accounts`, `check`, `watch`.
Nothing here touches the user's own profile or servers.
"""
import argparse
import base64
import ctypes
import email.header
import email.policy
import email.utils
import json
import os
import re
import signal
import socketserver
import sys
import threading
import time
from email.message import EmailMessage

USER = "me@example.test"
PASSWORD = "secret"

# --- the profile ---


class SECItem(ctypes.Structure):
    _fields_ = [("type", ctypes.c_int), ("data", ctypes.c_void_p),
                ("len", ctypes.c_uint)]


def sdr_encrypt(nss, text):
    data = ctypes.create_string_buffer(text.encode())
    item = SECItem(0, ctypes.cast(data, ctypes.c_void_p), len(text))
    key = SECItem(0, None, 0)
    out = SECItem(0, None, 0)
    if nss.PK11SDR_Encrypt(ctypes.byref(key), ctypes.byref(item),
                           ctypes.byref(out), None) != 0:
        sys.exit("PK11SDR_Encrypt failed")
    blob = ctypes.string_at(out.data, out.len)
    return base64.b64encode(blob).decode()


def make_profile(d, port, smtp_port=2525, smtp_tls="starttls"):
    os.makedirs(d, exist_ok=True)
    nss = ctypes.CDLL("libnss3.so")
    nss.NSS_InitReadWrite.argtypes = [ctypes.c_char_p]
    nss.PK11_GetInternalKeySlot.restype = ctypes.c_void_p
    nss.PK11_InitPin.argtypes = [ctypes.c_void_p, ctypes.c_char_p,
                                 ctypes.c_char_p]
    nss.PK11_NeedUserInit.argtypes = [ctypes.c_void_p]
    nss.PK11_FreeSlot.argtypes = [ctypes.c_void_p]
    if nss.NSS_InitReadWrite(("sql:" + d).encode()) != 0:
        sys.exit("NSS_InitReadWrite failed")
    slot = nss.PK11_GetInternalKeySlot()
    if nss.PK11_NeedUserInit(slot):
        nss.PK11_InitPin(slot, b"", b"")
    nss.PK11_FreeSlot(slot)
    user = sdr_encrypt(nss, USER)
    pw = sdr_encrypt(nss, PASSWORD)
    nss.NSS_Shutdown()
    logins = {"nextId": 3, "version": 3, "logins": [{
        "id": i + 1, "hostname": host, "httpRealm": host,
        "formSubmitURL": None, "usernameField": "", "passwordField": "",
        "encryptedUsername": user, "encryptedPassword": pw,
        "guid": "{%d}" % i, "encType": 1, "timeCreated": 0,
        "timeLastUsed": 0, "timePasswordChanged": 0, "timesUsed": 1}
        for i, host in enumerate(["imap://127.0.0.1", "smtp://127.0.0.1"])]}
    with open(os.path.join(d, "logins.json"), "w") as f:
        json.dump(logins, f)
    prefs = [
        ("mail.accountmanager.accounts", "account1,account2"),
        ("mail.account.account1.server", "server1"),
        ("mail.account.account1.identities", "id1"),
        ("mail.account.account2.server", "server2"),
        ("mail.server.server1.type", "imap"),
        ("mail.server.server1.hostname", "127.0.0.1"),
        ("mail.server.server1.port", port),
        ("mail.server.server1.socketType", 0),
        ("mail.server.server1.userName", USER),
        ("mail.server.server1.name", "Fake mail"),
        ("mail.server.server2.type", "none"),
        ("mail.server.server2.hostname", "Local Folders"),
        ("mail.identity.id1.useremail", USER),
        ("mail.identity.id1.fullName", "Me Myself"),
        ("mail.identity.id1.smtpServer", "smtp1"),
        ("mail.identity.id1.fcc_folder", "imap://me%40example.test@"
                                          "127.0.0.1/Sent"),
        ("mail.smtpservers", "smtp1"),
        ("mail.smtpserver.smtp1.hostname", "127.0.0.1"),
        ("mail.smtpserver.smtp1.port", smtp_port),
        ("mail.smtpserver.smtp1.try_ssl",
         {"none": 0, "starttls": 2, "ssl": 3}[smtp_tls]),
        ("mail.smtpserver.smtp1.authMethod", 3),
        ("mail.smtpserver.smtp1.username", USER),
    ]
    with open(os.path.join(d, "prefs.js"), "w") as f:
        f.write("// Mozilla User Preferences\n")
        for k, v in prefs:
            f.write("user_pref(%s, %s);\n" % (json.dumps(k), json.dumps(v)))
    print("profile in %s: account 127.0.0.1:%d, SMTP 127.0.0.1:%d (%s), "
          "%s / %s" % (d, port, smtp_port, smtp_tls, USER, PASSWORD))


# --- the messages ---

def png(w, h, rgb):
    """a w x h PNG of one colour"""
    import struct
    import zlib

    def chunk(kind, data):
        c = kind + data
        return struct.pack(">I", len(data)) + c + struct.pack(
            ">I", zlib.crc32(c) & 0xffffffff)
    rows = b"".join(b"\0" + bytes(rgb) * w for _ in range(h))
    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def msg(frm, to, subject, when, text=None, html=None, files=(), cc=None,
        flowed=False, charset="utf-8", related=()):
    m = EmailMessage(policy=email.policy.SMTP)
    m["From"] = frm
    m["To"] = to
    if cc:
        m["Cc"] = cc
    m["Subject"] = subject
    m["Date"] = email.utils.format_datetime(when)
    m["Message-ID"] = email.utils.make_msgid(domain="example.test")
    if text is not None:
        m.set_content(text, charset=charset,
                      cte="quoted-printable" if charset != "utf-8" else None)
        if flowed:
            m.set_param("format", "flowed")
    if html is not None:
        if text is None:
            m.set_content(html, subtype="html")
        else:
            m.add_alternative(html, subtype="html")
        # pictures the HTML names by cid: (multipart/related)
        for cid, ctype, data in related:
            maintype, subtype = ctype.split("/")
            m.get_body(("html",)).add_related(data, maintype=maintype,
                                              subtype=subtype,
                                              cid="<%s>" % cid)
    for name, ctype, data in files:
        maintype, subtype = ctype.split("/")
        m.add_attachment(data, maintype=maintype, subtype=subtype,
                         filename=name)
    return m.as_bytes()


def seed():
    import datetime
    now = datetime.datetime.now(datetime.timezone.utc)
    d = datetime.timedelta
    out = []
    for i in range(1, 181):
        out.append((msg("Newsletter <news@shop.example>", USER,
                        "Weekly deals #%d" % i, now - d(days=200 - i),
                        text="Deals number %d.\n" % i,
                        html="<h1>Deals #%d</h1><p>Only <b>this</b> week: "
                             "<a href='https://shop.example/%d'>shop</a>"
                             "</p><img src='https://track.example/p.gif' "
                             "alt='[pixel]'>" % (i, i)), {"\\Seen"}))
    out.append((msg("=?utf-8?q?J=C3=BCrgen_M=C3=BCller?= <jm@example.de>",
                    USER, "=?utf-8?b?R3LDvMOfZSBhdXMgS8O2bG4=?=",
                    now - d(days=3),
                    text="Hallo,\n\nanbei die Rechnung und ein Foto.\n\n"
                         "> Kannst du mir die Rechnung schicken?\n"
                         ">> Welche denn?\n> Die vom September.\n\n"
                         "Viele Grüße\nJürgen\n-- \nJürgen Müller\n"
                         "https://example.de/jm",
                    files=[("Rechnung 09-2026.pdf", "application/pdf",
                            b"%PDF-1.4\n% fake\n" + b"x" * 30000),
                           ("Grüße.txt", "text/plain",
                            "äöü\n".encode())]), set()))
    out.append((msg("Anna Berg <anna@example.org>", USER,
                    "Re: Termin Freitag", now - d(hours=5),
                    cc="Bob <bob@example.org>",
                    text="Hi,\n\n14 Uhr passt mir. This line is long "
                         "enough that a flowed sender would have wrapped "
                         "it softly into two lines. \nSee you!\n",
                    flowed=True), {"\\Seen", "\\Answered"}))
    out.append((msg("GitHub <noreply@github.example>", USER,
                    "[ctui] PR #12 merged", now - d(hours=2),
                    text="Merged.\n",
                    html="<p>Merged <a href='https://github.example/ctui/"
                         "pull/12'>#12</a> into <code>main</code>.</p>"
                         "<ul><li>one</li><li>two</li></ul>"
                         "<blockquote>quoted html</blockquote>"),
                set()))
    out.append((msg("Photo Club <club@photo.example>", USER,
                    "This week's picture", now - d(hours=1),
                    text="This week's picture is attached.\n",
                    html="<h2>This week</h2><p><img src='cid:pic@photo."
                         "example' alt='[the picture]' width=64 height=32>"
                         "</p><p>And one on the web: <img src='https://"
                         "photo.example/remote.png' alt='[remote]'></p>",
                    related=[("pic@photo.example", "image/png",
                              png(64, 32, (200, 40, 40)))]),
                set()))
    out.append((msg("Strato <noreply@strato.example>", USER,
                    "Ihre Rechnung", now - d(minutes=30),
                    text="Sehr geehrter Kunde,\n\nIhre Rechnung für "
                         "September ist da.\n", charset="iso-8859-1"),
                {"\\Flagged"}))
    return out


class Box:
    def __init__(self, name, attrs, msgs=()):
        self.name = name
        self.attrs = attrs
        self.validity = 42
        self.msgs = []  # [uid, flags, bytes, internal]
        self.next = 1
        for raw, flags in msgs:
            self.add(raw, flags)

    def add(self, raw, flags=()):
        self.msgs.append([self.next, set(flags), raw, time.time()])
        self.next += 1


CAPS = "IMAP4rev1 IDLE SPECIAL-USE MOVE UIDPLUS LITERAL+"
LOCK = threading.RLock()
BOXES = {}
IDLERS = []


def q(s):
    if s is None:
        return "NIL"
    s = str(s)
    if any(c in s for c in "\r\n") or any(ord(c) > 127 for c in s):
        b = s.encode()
        return "{%d}\r\n" % len(b) + b.decode("latin-1")
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def addrs(v):
    if not v:
        return "NIL"
    out = []
    for name, addr in email.utils.getaddresses([v]):
        local, _, host = addr.partition("@")
        out.append("(%s NIL %s %s)" % (q(name or None), q(local), q(host)))
    return "(" + "".join(out) + ")"


def envelope(m):
    h = lambda k: m.get(k) if k in m else None
    raw = lambda k: str(m.get(k)) if k in m else None
    return "(%s %s %s %s %s %s %s NIL NIL %s)" % (
        q(raw("Date")), q(raw("Subject")), addrs(raw("From")),
        addrs(raw("From")), addrs(raw("Reply-To") or raw("From")),
        addrs(raw("To")), addrs(raw("Cc")), q(h("Message-ID")))


def params(part):
    ps = []
    for k, v in part.get_params()[1:] if part.get_params() else []:
        ps += [q(k.upper()), q(v)]
    return "(" + " ".join(ps) + ")" if ps else "NIL"


def bodystructure(part):
    if part.is_multipart():
        kids = "".join(bodystructure(p) for p in part.get_payload())
        return "(%s %s NIL NIL NIL)" % (kids, q(part.get_content_subtype()
                                              .upper()))
    payload = wire(part)
    size = len(payload)
    enc = (part.get("Content-Transfer-Encoding") or "7BIT").upper()
    disp = "NIL"
    if part.get_content_disposition():
        fn = part.get_filename()
        disp = "(%s %s)" % (q(part.get_content_disposition().upper()),
                            "(%s %s)" % (q("FILENAME"), q(fn)) if fn
                            else "NIL")
    main = part.get_content_maintype().upper()
    extra = " %d" % (payload.count(b"\n") + 1) if main == "TEXT" else ""
    cid = part.get("Content-ID")
    return "(%s %s %s %s NIL %s %d%s NIL %s NIL NIL)" % (
        q(main), q(part.get_content_subtype().upper()), params(part),
        q(cid) if cid else "NIL", q(enc), size, extra, disp)


def wire(part):
    """a leaf's body as sent: 8-bit ones as their bytes (get_payload()
    would give them decoded with their charset)"""
    cte = (part.get("Content-Transfer-Encoding") or "7bit").lower()
    if cte in ("8bit", "binary"):
        return part.get_payload(decode=True) or b""
    payload = part.get_payload()
    return b"" if isinstance(payload, list) else payload.encode(
        "latin-1", "replace")


def section(m, sec):
    part = m
    for n in sec.split("."):
        n = int(n)
        if part.is_multipart():
            part = part.get_payload()[n - 1]
        elif n != 1:
            return None
    return wire(part)


def parse(raw):
    return email.message_from_bytes(raw, policy=email.policy.compat32)


class Handler(socketserver.StreamRequestHandler):
    def send(self, s):
        if isinstance(s, str):
            s = s.encode("latin-1", "replace")
        self.wfile.write(s + b"\r\n")
        self.wfile.flush()

    def handle(self):
        self.box = None
        self.idle = None
        self.known = 0
        self.send("* OK [CAPABILITY %s] fake ready" % CAPS)
        while True:
            line = self.rfile.readline()
            if not line:
                return
            line = line.decode("utf-8", "replace").rstrip("\r\n")
            # literals ("{N}" / "{N+}" ending the line) read in place
            while not self.idle:
                m = re.search(r"\{(\d+)(\+?)\}$", line)
                if not m or line.upper().split(" ")[1:2] == ["APPEND"]:
                    break
                if not m.group(2):
                    self.send("+ go ahead")
                data = self.rfile.read(int(m.group(1)))
                more = self.rfile.readline().decode("utf-8", "replace")
                line = (line[:m.start()] + "\x00LIT" +
                        data.decode("utf-8", "replace") + "\x00" +
                        more.rstrip("\r\n"))
            if self.idle:
                if line.upper() == "DONE":
                    with LOCK:
                        IDLERS.remove(self)
                    self.send("%s OK IDLE done" % self.idle)
                    self.idle = None
                continue
            if LOG_COMMANDS:
                print("C: " + (line if " LOGIN " not in line.upper()
                               else line.split(" LOGIN ")[0] + " LOGIN ..."),
                      flush=True)
            tag, _, rest = line.partition(" ")
            verb, _, args = rest.partition(" ")
            verb = verb.upper()
            try:
                if not self.command(tag, verb, args):
                    return
            except Exception as e:  # a bad command: say so, go on
                self.send("%s BAD %s" % (tag, e))

    def exists(self):
        """what changed in the open box since this connection looked"""
        if self.box and len(self.box.msgs) != self.known:
            self.known = len(self.box.msgs)
            self.send("* %d EXISTS" % self.known)

    def command(self, tag, verb, args):
        with LOCK:
            return self.locked(tag, verb, args)

    def locked(self, tag, verb, args):
        if verb == "CAPABILITY":
            self.send("* CAPABILITY " + CAPS)
        elif verb == "LOGIN":
            if args.split() != [USER, PASSWORD]:
                self.send("%s NO [AUTHENTICATIONFAILED] nope" % tag)
                return True
        elif verb == "LIST":
            for b in BOXES.values():
                self.send('* LIST (%s) "/" %s' % (" ".join(b.attrs),
                                                  q(b.name)))
        elif verb == "STATUS":
            name = re.match(r'"?([^"(]*)"? ', args).group(1).strip()
            b = BOXES[name]
            unseen = sum(1 for m in b.msgs if "\\Seen" not in m[1])
            self.send("* STATUS %s (MESSAGES %d UNSEEN %d UIDNEXT %d "
                      "UIDVALIDITY %d)" % (q(name), len(b.msgs), unseen,
                                           b.next, b.validity))
        elif verb in ("SELECT", "EXAMINE"):
            name = args.strip('"')
            if name not in BOXES:
                self.send("%s NO [NONEXISTENT] no such folder" % tag)
                return True
            self.box = BOXES[name]
            self.known = len(self.box.msgs)
            self.send("* %d EXISTS" % self.known)
            self.send("* OK [UIDVALIDITY %d] v" % self.box.validity)
            self.send("* OK [UIDNEXT %d] n" % self.box.next)
        elif verb == "UID" or verb == "FETCH":
            by_uid = verb == "UID"
            if by_uid:
                verb, _, args = args.partition(" ")
                verb = verb.upper()
            if verb == "SEARCH":
                toks = tokens(args)
                if toks[:1] == ["RETURN"]:
                    toks = toks[2:]
                if toks[:1] == ["CHARSET"]:
                    toks = toks[2:]
                keys = []
                while toks:
                    keys.append(criterion(toks, self.box))
                msgs = [m for m in self.box.msgs if all(k(m) for k in keys)]
                self.send("* SEARCH" + "".join(" %d" % m[0] for m in msgs))
            elif verb in ("MOVE", "COPY"):
                spec, _, dest = args.partition(" ")
                dest = dest.strip('"')
                if dest not in BOXES:
                    self.send("%s NO [TRYCREATE] no such folder" % tag)
                    return True
                picked = self.pick(spec, True)
                d = BOXES[dest]
                src_uids, dst_uids = [], []
                for seq, m in picked:
                    src_uids.append(m[0])
                    d.add(m[2], m[1] - {"\\Deleted"})
                    d.msgs[-1][3] = m[3]
                    dst_uids.append(d.next - 1)
                notify(d)
                code = "COPYUID %d %s %s" % (d.validity, uidset(src_uids),
                                             uidset(dst_uids))
                if not picked:
                    code = None
                if verb == "COPY":
                    self.exists()
                    self.send("%s OK %sCOPY done" % (
                        tag, "[%s] " % code if code else ""))
                    return True
                if code:
                    self.send("* OK [%s] moved" % code)
                self.remove([m[0] for _, m in picked])
            elif verb == "EXPUNGE":  # UID EXPUNGE set
                gone = [m[0] for _, m in self.pick(args, True)
                        if "\\Deleted" in m[1]]
                self.remove(gone)
            elif verb == "FETCH":
                self.fetch(args, by_uid)
            elif verb == "STORE":
                self.store(args)
        elif verb == "APPEND":
            m = re.match(r'"?([^"]+?)"? (\(([^)]*)\) )?("[^"]*" )?\{(\d+)\+?\}$',
                         args)
            if not m:
                self.send("%s BAD APPEND syntax" % tag)
                return True
            name, flags, size = m.group(1), m.group(3), int(m.group(5))
            if not args.endswith("+}"):
                self.send("+ go ahead")
            raw = self.rfile.read(size)
            self.rfile.readline()  # the command's CRLF after the literal
            if name not in BOXES:
                self.send("%s NO [TRYCREATE] no such folder" % tag)
                return True
            b = BOXES[name]
            b.add(raw, set((flags or "").split()))
            print("appended %d bytes to %s" % (size, name), flush=True)
            for h in list(IDLERS):
                if h.box is b:
                    try:
                        h.exists()
                    except OSError:
                        pass
            self.exists()
            self.send("%s OK [APPENDUID %d %d] APPEND done" %
                      (tag, b.validity, b.next - 1))
            return True
        elif verb == "EXPUNGE":
            self.remove([m[0] for m in self.box.msgs if "\\Deleted" in m[1]])
        elif verb == "IDLE":
            self.idle = tag
            with LOCK:
                IDLERS.append(self)
            self.send("+ idling")
            return True
        elif verb == "NOOP":
            pass
        elif verb == "LOGOUT":
            self.send("* BYE bye")
            self.send("%s OK" % tag)
            return False
        else:
            self.send("%s BAD unknown" % tag)
            return True
        self.exists()
        self.send("%s OK %s done" % (tag, verb))
        return True

    def remove(self, uids):
        """uids out of the open box: EXPUNGE told here and to its idlers"""
        b = self.box
        for uid in sorted(uids, reverse=True):
            seq = next((i for i, m in enumerate(b.msgs, 1) if m[0] == uid),
                       None)
            if seq is None:
                continue
            del b.msgs[seq - 1]
            for h in [self] + [i for i in IDLERS if i is not self]:
                if h.box is b:
                    try:
                        h.known -= 1
                        h.send("* %d EXPUNGE" % seq)
                    except OSError:
                        pass
        print("removed %d from %s" % (len(uids), b.name), flush=True)

    def pick(self, spec, by_uid):
        out = []
        for i, m in enumerate(self.box.msgs, 1):
            key = m[0] if by_uid else i
            for r in spec.split(","):
                lo, _, hi = r.partition(":")
                lo = int(lo)
                hi = lo if not hi else (10**9 if hi == "*" else int(hi))
                if lo <= key <= hi:
                    out.append((i, m))
                    break
        return out

    def fetch(self, args, by_uid):
        spec, _, items = args.partition(" ")
        items = items.strip("()").upper()
        for seq, m in self.pick(spec, by_uid):
            uid, flags, raw, internal = m
            p = parse(raw)
            out = ["UID %d" % uid]
            if "FLAGS" in items.split():
                out.append("FLAGS (%s)" % " ".join(sorted(flags)))
            if "ENVELOPE" in items:
                out.append("ENVELOPE " + envelope(p))
            if "INTERNALDATE" in items:
                out.append('INTERNALDATE "%s"' % time.strftime(
                    "%d-%b-%Y %H:%M:%S +0000", time.gmtime(internal)))
            if "RFC822.SIZE" in items:
                out.append("RFC822.SIZE %d" % len(raw))
            if "BODYSTRUCTURE" in items:
                out.append("BODYSTRUCTURE " + bodystructure(p))
            for sec, part in re.findall(r"BODY\.PEEK\[([0-9.]*)\](<[0-9.]+>)?",
                                        items):
                b = section(p, sec) if sec else raw
                if b is None:
                    out.append("BODY[%s] NIL" % sec)
                    continue
                if part:
                    b = b[:int(part.strip("<>").split(".")[1])]
                out.append("BODY[%s]%s {%d}\r\n%s" % (
                    sec, "<0>" if part else "", len(b), b.decode("latin-1")))
            self.send("* %d FETCH (%s)" % (seq, " ".join(out)))

    def store(self, args):
        spec, op, flags = args.split(" ", 2)
        flags = set(flags.strip("()").split())
        for seq, m in self.pick(spec, True):
            if op.startswith("+"):
                m[1] |= flags
            else:
                m[1] -= flags
            if "SILENT" not in op.upper():
                self.send("* %d FETCH (UID %d FLAGS (%s))" %
                          (seq, m[0], " ".join(sorted(m[1]))))


def tokens(s):
    """a command's arguments: atoms (upper-cased), strings (quoted or
    literal, as they are), "(" and ")" """
    out = []
    i = 0
    while i < len(s):
        c = s[i]
        if c == " ":
            i += 1
        elif c in "()":
            out.append(c)
            i += 1
        elif c == '"':
            j, v = i + 1, ""
            while s[j] != '"':
                if s[j] == "\\":
                    j += 1
                v += s[j]
                j += 1
            out.append(("s", v))
            i = j + 1
        elif s.startswith("\x00LIT", i):
            j = s.index("\x00", i + 4)
            out.append(("s", s[i + 4:j]))
            i = j + 1
        else:
            j = i
            while j < len(s) and s[j] not in " ()":
                j += 1
            out.append(s[i:j].upper())
            i = j
    return out


def text_of(v):
    return v[1] if isinstance(v, tuple) else v


def header(m, name):
    p = parse(m[2])
    out = []
    for v in p.get_all(name) or []:
        out.append(str(email.header.make_header(email.header.decode_header(
            str(v)))))
    return " ".join(out)


def body(m):
    p = parse(m[2])
    out = []
    for part in p.walk():
        if part.get_content_maintype() == "text":
            b = part.get_payload(decode=True) or b""
            out.append(b.decode(part.get_content_charset() or "utf-8",
                                "replace"))
    return "\n".join(out)


def day(m):
    d = email.utils.parsedate_to_datetime(header(m, "Date") or
                                          "Thu, 1 Jan 1970 00:00:00 +0000")
    return d.date()


def imap_day(s):
    import datetime
    return datetime.datetime.strptime(s, "%d-%b-%Y").date()


def uidset(uids):
    out, run = [], None
    for u in sorted(uids):
        if run and u == run[1] + 1:
            run[1] = u
        else:
            run = [u, u]
            out.append(run)
    return ",".join("%d" % a if a == b else "%d:%d" % (a, b) for a, b in out)


def criterion(t, box):
    """the next search key off t: a predicate on a message"""
    k = t.pop(0)
    has = lambda f: lambda m: f in m[1]
    hasnt = lambda f: lambda m: f not in m[1]
    within = lambda hay, needle: needle.lower() in hay.lower()
    if k == "(":
        keys = []
        while t[0] != ")":
            keys.append(criterion(t, box))
        t.pop(0)
        return lambda m: all(f(m) for f in keys)
    simple = {"ALL": lambda m: True, "SEEN": has("\\Seen"),
              "UNSEEN": hasnt("\\Seen"), "FLAGGED": has("\\Flagged"),
              "UNFLAGGED": hasnt("\\Flagged"),
              "ANSWERED": has("\\Answered"),
              "UNANSWERED": hasnt("\\Answered"), "DRAFT": has("\\Draft"),
              "DELETED": has("\\Deleted")}
    if k in simple:
        return simple[k]
    if k == "NOT":
        f = criterion(t, box)
        return lambda m: not f(m)
    if k == "OR":
        a, b = criterion(t, box), criterion(t, box)
        return lambda m: a(m) or b(m)
    if k in ("FROM", "TO", "CC", "SUBJECT"):
        v = text_of(t.pop(0))
        name = k.capitalize() if k != "CC" else "Cc"
        return lambda m: within(header(m, name), v)
    if k == "BODY":
        v = text_of(t.pop(0))
        return lambda m: within(body(m), v)
    if k == "TEXT":
        v = text_of(t.pop(0))
        return lambda m: within(m[2].decode("utf-8", "replace") + body(m), v)
    if k == "HEADER":
        name, v = text_of(t.pop(0)), text_of(t.pop(0))
        return lambda m: within(header(m, name), v)
    if k == "KEYWORD":
        v = text_of(t.pop(0)).lower()
        return lambda m: any(f.lower() == v for f in m[1])
    if k in ("SINCE", "BEFORE", "ON"):
        d = imap_day(text_of(t.pop(0)).title())
        return {"SINCE": lambda m: day(m) >= d,
                "BEFORE": lambda m: day(m) < d,
                "ON": lambda m: day(m) == d}[k]
    if k in ("LARGER", "SMALLER"):
        n = int(t.pop(0))
        return (lambda m: len(m[2]) > n) if k == "LARGER" else \
            (lambda m: len(m[2]) < n)
    if k == "UID":  # a:b ("*" = the last, as RFC 9051)
        spec = t.pop(0)
        top = box.msgs[-1][0] if box.msgs else 0
        runs = []
        for r in spec.split(","):
            lo, _, hi = r.partition(":")
            lo = top if lo == "*" else int(lo)
            hi = lo if not hi else top if hi == "*" else int(hi)
            runs.append((min(lo, hi), max(lo, hi)))
        return lambda m: any(lo <= m[0] <= hi for lo, hi in runs)
    raise ValueError("search key %s" % k)


def notify(b):
    """b's idlers told how many it has now"""
    for h in list(IDLERS):
        if h.box is b:
            try:
                h.exists()
            except OSError:
                pass


def deliver(*_):
    import datetime
    with LOCK:
        n = len(BOXES["INBOX"].msgs)
        BOXES["INBOX"].add(msg(
            "Pushed Person <push@example.net>", USER, "New mail #%d" % n,
            datetime.datetime.now(datetime.timezone.utc),
            text="Arrived while you were idling.\n"))
        for h in list(IDLERS):
            if h.box is BOXES["INBOX"]:
                try:
                    h.exists()
                except OSError:
                    pass
    print("delivered one", flush=True)


def expunge(*_):
    with LOCK:
        b = BOXES["INBOX"]
        if len(b.msgs) < 3:
            return
        seq = len(b.msgs) - 2
        uid = b.msgs[seq - 1][0]
        del b.msgs[seq - 1]
        for h in list(IDLERS):
            if h.box is b:
                try:
                    h.known -= 1
                    h.send("* %d EXPUNGE" % seq)
                except OSError:
                    pass
    print("expunged uid %d" % uid, flush=True)


LOG_COMMANDS = False


def watch_inbox(d):
    """mailsink's catches in d delivered into INBOX as they come"""
    seen = set(os.listdir(d)) if os.path.isdir(d) else set()
    while True:
        time.sleep(0.5)
        try:
            names = set(os.listdir(d))
        except OSError:
            continue
        for n in sorted(names - seen, key=lambda n: (len(n), n)):
            if not n.endswith(".eml"):
                continue
            with open(os.path.join(d, n), "rb") as f:
                raw = f.read()
            with LOCK:
                BOXES["INBOX"].add(raw)
                for h in list(IDLERS):
                    if h.box is BOXES["INBOX"]:
                        try:
                            h.exists()
                        except OSError:
                            pass
            print("delivered %s from the sink" % n, flush=True)
        seen = names


def serve(port, inbox=None):
    BOXES["INBOX"] = Box("INBOX", ["\\HasNoChildren"], seed())
    BOXES["Drafts"] = Box("Drafts", ["\\Drafts"])
    BOXES["Sent"] = Box("Sent", ["\\Sent"], [(msg(
        "Me Myself <%s>" % USER, "Anna Berg <anna@example.org>",
        "Termin Freitag", __import__("datetime").datetime.now(
            __import__("datetime").timezone.utc), text="Passt 14 Uhr?\n"),
        {"\\Seen"})])
    import datetime
    old = datetime.datetime(2025, 3, 14, 9, 30, tzinfo=datetime.timezone.utc)
    BOXES["Archiv"] = Box("Archiv", ["\\HasChildren", "\\Archive"])
    BOXES["Archiv/2025"] = Box("Archiv/2025", ["\\HasNoChildren"], [
        (msg("Anna Berg <anna@example.org>", USER, "Rechnung Mai 2025",
             old, text="Die Rechnung vom Mai, wie besprochen.\n"),
         {"\\Seen"}),
        (msg("Jürgen Müller <jm@example.de>", USER, "Grillen am Samstag",
             old + datetime.timedelta(days=60), text="Wer bringt was?\n"),
         {"\\Seen", "\\Flagged"})])
    BOXES["Junk"] = Box("Junk", ["\\Junk"], [(msg(
        "Prize Desk <win@prize.example>", USER, "You won a Rechnung",
        old, text="Click here.\n"), set())])
    BOXES["Trash"] = Box("Trash", ["\\Trash"])
    signal.signal(signal.SIGUSR1, deliver)
    signal.signal(signal.SIGUSR2, expunge)
    if inbox:
        threading.Thread(target=watch_inbox, args=(inbox,),
                         daemon=True).start()
    socketserver.ThreadingTCPServer.allow_reuse_address = True
    socketserver.ThreadingTCPServer.daemon_threads = True
    with socketserver.ThreadingTCPServer(("127.0.0.1", port), Handler) as s:
        print("fake IMAP on 127.0.0.1:%d (pid %d; kill -USR1 delivers)" %
              (port, os.getpid()), flush=True)
        s.serve_forever()


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawTextHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("profile")
    p.add_argument("dir")
    p.add_argument("--port", type=int, default=14300)
    p.add_argument("--smtp-port", type=int, default=2525)
    p.add_argument("--smtp-tls", choices=["starttls", "ssl", "none"],
                   default="starttls")
    s = sub.add_parser("serve")
    s.add_argument("--port", type=int, default=14300)
    s.add_argument("--log", action="store_true",
                   help="print each command as it comes")
    s.add_argument("--inbox", metavar="DIR",
                   help="deliver what tools/mailsink catches in DIR")
    s.add_argument("--plain", action="store_true",
                   help="no MOVE, no UIDPLUS, no LITERAL+ (the fallbacks)")
    a = ap.parse_args()
    if a.cmd == "profile":
        make_profile(a.dir, a.port, a.smtp_port, a.smtp_tls)
    else:
        global LOG_COMMANDS, CAPS
        LOG_COMMANDS = a.log
        if a.plain:
            CAPS = "IMAP4rev1 IDLE SPECIAL-USE"
        serve(a.port, a.inbox)


if __name__ == "__main__":
    main()
