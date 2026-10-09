#!/usr/bin/env python3
"""A fake Qobuz for ctui-qobuz's headless runs (apps/qobuz): the API methods
it calls, answering as Qobuz does as far as known (notes/music-streaming.md),
and the files they point to.

  tools/qobuz_fake.py conf DIR --port N   writes DIR/qobuz.json (made-up
                                          keys, music_dir DIR/music, the
                                          endpoints this server's)
  tools/qobuz_fake.py serve --port N      serves until killed

Then `CTUI_WM_QOBUZ=DIR/qobuz.json XDG_STATE_HOME=DIR/state ctui-qobuz
login good` (any other code is refused), `purchases`, `sync`. Bought: the
album "Night Songs" (two tracks: the second one only a 30 s sample) and
the single "Single". getFileUrl checks the request's signature against
the made-up secret and wants the token login gave; each request is logged
to stderr (the signature cut)."""
import argparse
import hashlib
import http.server
import json
import os
import sys
import urllib.parse

APP_ID = "100000000"
SECRET = "0123456789abcdef0123456789abcdef"
PRIVATE_KEY = "PK"
TOKEN = "faketoken"


def flac(title):
    """a tiny FLAC file: STREAMINFO, a comment, padding, made-up frames"""
    def block(last, typ, data):
        return bytes([(0x80 if last else 0) | typ]) + \
            len(data).to_bytes(3, "big") + data

    def le(n):
        return n.to_bytes(4, "little")
    c = ("TITLE=" + title).encode()
    vc = le(4) + b"fake" + le(1) + le(len(c)) + c
    return (b"fLaC" + block(0, 0, bytes(34)) + block(0, 4, vc) +
            block(1, 1, bytes(64)) + os.urandom(200000))


def album(base):
    return {
        "id": "A1", "title": "Night Songs", "version": "Deluxe",
        "artist": {"name": "The Band"}, "release_date_original": "2011-03-14",
        "genre": {"name": "Rock"}, "label": {"name": "Label"}, "upc": "0123",
        "media_count": 1, "tracks_count": 2,
        "image": {"large": base + "/img/a1.jpg"},
        "tracks": {"items": [
            {"id": 11, "title": "Opening", "track_number": 1,
             "performer": {"name": "The Band"}, "isrc": "GB0001",
             "maximum_bit_depth": 24, "maximum_sampling_rate": 96},
            {"id": 12, "title": "Second", "version": "Live",
             "track_number": 2}]}}


class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        line = fmt % args
        i = line.find("request_sig=")
        if i >= 0:
            line = line[:i + 12] + "..."
        sys.stderr.write(line + "\n")

    def reply(self, status, body, ctype="application/json"):
        if not isinstance(body, bytes):
            body = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def error(self, code, message):
        self.reply(code, {"status": "error", "code": code,
                          "message": message})

    def do_POST(self):
        self.do_GET()

    def do_GET(self):
        u = urllib.parse.urlsplit(self.path)
        q = dict(urllib.parse.parse_qsl(u.query))
        base = "http://%s" % self.headers.get("Host")
        path = u.path
        if path.startswith("/img/"):
            return self.reply(200, b"\xff\xd8fakejpeg", "image/jpeg")
        if path.startswith("/file/"):
            return self.reply(200, flac(path[6:]), "audio/flac")
        if not path.startswith("/api.json/0.2/"):
            return self.reply(404, b"no", "text/plain")
        method = path[len("/api.json/0.2/"):]
        if self.headers.get("X-App-Id") != APP_ID:
            return self.error(400, "Invalid or missing app_id parameter")
        if method == "oauth/callback":
            if q.get("code") != "good" or q.get("private_key") != PRIVATE_KEY:
                return self.error(400, "Invalid code")
            return self.reply(200, {"token": TOKEN, "user_id": 42})
        if self.headers.get("X-User-Auth-Token") != TOKEN:
            return self.error(401, "User authentication is required.")
        if method == "user/login":
            return self.reply(200, {"user": {
                "id": 42, "display_name": "Fake User", "credential": {
                    "label": "x", "parameters": {
                        "short_label": "Studio", "lossless_streaming": True,
                        "hires_streaming": True}}}})
        if method == "purchase/getUserPurchases":
            if q.get("type") == "albums":
                return self.reply(200, {"albums": {
                    "offset": 0, "limit": 50, "total": 1, "items": [
                        {"id": "A1", "title": "Night Songs",
                         "artist": {"name": "The Band"}, "tracks_count": 2,
                         "release_date_original": "2011-03-14"}]}})
            return self.reply(200, {"tracks": {
                "offset": 0, "limit": 50, "total": 1, "items": [
                    {"id": 21, "title": "Single", "track_number": 1,
                     "performer": {"name": "Solo"},
                     "album": {"id": "A2", "title": "Single",
                               "artist": {"name": "Solo"},
                               "released_at": 1600000000}}]}})
        if method == "album/get":
            return self.reply(200, album(base))
        if method == "track/getFileUrl":
            ts, sig = q.pop("request_ts", ""), q.pop("request_sig", "")
            raw = "trackgetFileUrl" + "".join(
                k + q[k] for k in sorted(q)) + ts + SECRET
            if hashlib.md5(raw.encode()).hexdigest() != sig:
                return self.error(400, "Invalid Request Signature parameter "
                                       "(request_sig)")
            tid = q.get("track_id")
            if tid == "12":
                return self.reply(200, {"track_id": 12, "sample": True,
                                        "url": base + "/file/12"})
            return self.reply(200, {
                "track_id": int(tid), "format_id": 27, "bit_depth": 24,
                "sampling_rate": 96, "mime_type": "audio/flac",
                "url": base + "/file/" + tid})
        return self.error(404, "No route " + method)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("what", choices=["conf", "serve"])
    ap.add_argument("dir", nargs="?")
    ap.add_argument("--port", type=int, default=8766)
    a = ap.parse_args()
    if a.what == "conf":
        if not a.dir:
            ap.error("conf needs DIR")
        os.makedirs(a.dir, exist_ok=True)
        base = "http://127.0.0.1:%d" % a.port
        path = os.path.join(a.dir, "qobuz.json")
        fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
        with os.fdopen(fd, "w") as f:
            json.dump({"app_id": APP_ID, "app_secret": SECRET,
                       "private_key": PRIVATE_KEY,
                       "music_dir": os.path.join(os.path.abspath(a.dir),
                                                 "music"),
                       "api": base + "/api.json/0.2/", "web": base}, f,
                      indent=1)
        print(path)
        return
    http.server.ThreadingHTTPServer(("127.0.0.1", a.port), H).serve_forever()


if __name__ == "__main__":
    main()
