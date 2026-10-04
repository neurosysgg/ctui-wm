#!/usr/bin/env python3
"""A browser profile with saved logins and a login site, for ctui-web's
saved logins headless (notes/password-manager.md, pw2):

  tools/pass_fake.py root DIR --port N [--primary PW]
      DIR made a Firefox-like root: installs.ini, profiles.ini and a
      profile with an NSS key4.db (primary password PW, none unsaid) and
      a logins.json of two logins for http://127.0.0.1:N (alice, bob)
  tools/pass_fake.py serve --port N
      the site: /login a POST login form (a search field, the user name,
      the password), /getlogin the same sent by GET, /session shows what
      a POST sent

Then: XDG_CONFIG_HOME=S ctui-web passwords DIR, and ctui-web
http://127.0.0.1:N/login under pty_harness (p fills)."""
import argparse
import base64
import ctypes
import http.server
import json
import os
import sys
import urllib.parse

LOGINS = [("alice", "alice-pw", "login", 2000), ("bob", "bob-pw", "", 1000)]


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
    return base64.b64encode(ctypes.string_at(out.data, out.len)).decode()


def make_root(root, port, primary):
    prof = os.path.join(root, "abc.default-release")
    os.makedirs(prof, exist_ok=True)
    with open(os.path.join(root, "installs.ini"), "w") as f:
        f.write("[ABCDEF]\nDefault=abc.default-release\nLocked=1\n")
    with open(os.path.join(root, "profiles.ini"), "w") as f:
        f.write("[Profile0]\nName=default\nIsRelative=1\nPath=unused\n"
                "Default=1\n[Profile1]\nName=used\nIsRelative=1\n"
                "Path=abc.default-release\n")
    nss = ctypes.CDLL("libnss3.so")
    nss.NSS_InitReadWrite.argtypes = [ctypes.c_char_p]
    nss.PK11_GetInternalKeySlot.restype = ctypes.c_void_p
    nss.PK11_InitPin.argtypes = [ctypes.c_void_p, ctypes.c_char_p,
                                 ctypes.c_char_p]
    nss.PK11_NeedUserInit.argtypes = [ctypes.c_void_p]
    nss.PK11_CheckUserPassword.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    nss.PK11_FreeSlot.argtypes = [ctypes.c_void_p]
    if nss.NSS_InitReadWrite(("sql:" + prof).encode()) != 0:
        sys.exit("NSS_InitReadWrite failed")
    slot = nss.PK11_GetInternalKeySlot()
    if nss.PK11_NeedUserInit(slot):
        nss.PK11_InitPin(slot, b"", primary.encode())
    if nss.PK11_CheckUserPassword(slot, primary.encode()) != 0:
        sys.exit("the key database has another primary password")
    origin = "http://127.0.0.1:%d" % port
    logins = []
    for i, (user, pw, field, used) in enumerate(LOGINS):
        logins.append({
            "id": i + 1, "hostname": origin, "httpRealm": None,
            "formSubmitURL": origin, "usernameField": field,
            "passwordField": "password" if field else "",
            "encryptedUsername": sdr_encrypt(nss, user),
            "encryptedPassword": sdr_encrypt(nss, pw),
            "guid": "{fake-%d}" % i, "encType": 1, "timeCreated": 0,
            "timeLastUsed": used, "timePasswordChanged": 0, "timesUsed": 1})
    nss.PK11_FreeSlot(slot)
    nss.NSS_Shutdown()
    with open(os.path.join(prof, "logins.json"), "w") as f:
        json.dump({"nextId": len(logins) + 1, "version": 3,
                   "logins": logins}, f)
    print(root)


FORM = ("<title>%s</title><h1>Sign in</h1>"
        "<form action=/search><input type=search name=q></form>"
        "<form action=/session method=%s><p>User: <input name=login>"
        "<p>Password: <input type=password name=password>"
        "<p><input type=submit value='Sign in'></form>")


class Site(http.server.BaseHTTPRequestHandler):
    def send(self, body):
        b = body.encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        path = self.path.split("?")[0]
        if path == "/login":
            self.send(FORM % ("Login", "post"))
        elif path == "/getlogin":
            self.send(FORM % ("GET login", "get"))
        else:
            self.send("<title>%s</title><p>GET %s" % (path, self.path))

    def do_POST(self):
        n = int(self.headers.get("Content-Length", 0))
        body = self.rfile.read(n).decode()
        got = urllib.parse.parse_qs(body)
        self.send("<title>Signed in</title><p>sent: %s" % " ".join(
            "%s=%s" % (k, v[0]) for k, v in sorted(got.items())))

    def log_message(self, fmt, *args):
        sys.stderr.write("site: " + fmt % args + "\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("root")
    r.add_argument("dir")
    r.add_argument("--port", type=int, required=True)
    r.add_argument("--primary", default="")
    s = sub.add_parser("serve")
    s.add_argument("--port", type=int, required=True)
    a = ap.parse_args()
    if a.cmd == "root":
        make_root(a.dir, a.port, a.primary)
    else:
        http.server.HTTPServer(("127.0.0.1", a.port), Site).serve_forever()


if __name__ == "__main__":
    main()
