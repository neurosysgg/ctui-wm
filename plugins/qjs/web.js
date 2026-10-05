// What a page's scripts reach the network and addresses with
// (notes/js-subset.md j1b): URL and URLSearchParams, Headers, Response,
// fetch(), XMLHttpRequest, FormData, Blob and File, AbortController. The
// network is one
// native, H.request(), its answers coming back through __answer(); the
// host sends only to the page's own site and refuses the rest at once.
// Built in ahead of prelude.js, which takes these from __web() as it
// makes the window.
"use strict";
globalThis.__web = function (H, EventTarget, Event) {
  // --- addresses ---

  const SPECIAL = { "http:": 80, "https:": 443, "ws:": 80, "wss:": 443, "ftp:": 21, "file:": null };
  const ABS = /^([a-zA-Z][a-zA-Z0-9+.-]*):/;

  // what a path, query or fragment keeps as it is: the rest goes as
  // percent-encoded UTF-8 (a space, quotes, non-ASCII)
  function escapeIn(s, keep) {
    let out = "";
    for (const ch of s) {
      const c = ch.codePointAt(0);
      if (c > 0x20 && c < 0x7f && !keep.test(ch)) out += ch;
      else if (c >= 0xd800 && c <= 0xdfff) out += "%EF%BF%BD"; // a lone half
      else out += encodeURIComponent(ch);
    }
    return out;
  }
  const PATH_ESC = /["<>`#?{}]/, QUERY_ESC = /["<>`#]/, FRAG_ESC = /["<>`]/;

  // RFC 3986's remove_dot_segments
  function dots(path) {
    const out = [];
    const segs = path.split("/");
    for (let i = 0; i < segs.length; i++) {
      const s = segs[i];
      if (s === "." || s.toLowerCase() === "%2e") {
        if (i === segs.length - 1) out.push("");
      } else if (s === ".." || /^(\.|%2e){2}$/i.test(s)) {
        if (out.length > 1) out.pop();
        if (i === segs.length - 1) out.push("");
      } else out.push(s);
    }
    return out.join("/");
  }

  // an absolute address's parts, or null
  function parse(s) {
    s = String(s).trim().replace(/[\t\n\r]/g, "");
    const m = ABS.exec(s);
    if (!m) return null;
    const protocol = m[1].toLowerCase() + ":";
    let rest = s.slice(m[0].length);
    const u = { protocol, username: "", password: "", hostname: "", port: "", pathname: "", search: "", hash: "", opaque: false };
    const hi = rest.indexOf("#");
    if (hi >= 0) { u.hash = rest.slice(hi); rest = rest.slice(0, hi); }
    const qi = rest.indexOf("?");
    if (qi >= 0) { u.search = rest.slice(qi); rest = rest.slice(0, qi); }
    if (protocol in SPECIAL) rest = rest.replace(/\\/g, "/");
    if (rest.startsWith("//")) {
      rest = rest.slice(2);
      const pe = rest.search(/\//);
      let auth = pe >= 0 ? rest.slice(0, pe) : rest;
      rest = pe >= 0 ? rest.slice(pe) : "";
      const at = auth.lastIndexOf("@");
      if (at >= 0) {
        const cred = auth.slice(0, at);
        auth = auth.slice(at + 1);
        const ci = cred.indexOf(":");
        u.username = ci >= 0 ? cred.slice(0, ci) : cred;
        u.password = ci >= 0 ? cred.slice(ci + 1) : "";
      }
      const pm = /^(\[[^\]]*\]|[^:]*)(?::(\d*))?$/.exec(auth);
      if (!pm) return null;
      u.hostname = pm[1].toLowerCase();
      if (/[\s<>^|%]/.test(u.hostname) && !u.hostname.startsWith("[")) return null;
      u.port = pm[2] || "";
      if (u.port !== "" && +u.port > 65535) return null;
      if (u.port !== "" && SPECIAL[protocol] === +u.port) u.port = "";
      if (u.port !== "") u.port = String(+u.port);
      if (protocol in SPECIAL && protocol !== "file:" && !u.hostname) return null;
      u.pathname = protocol in SPECIAL ? dots(rest || "/") : dots(rest);
    } else if (protocol in SPECIAL) {
      // "http:example.org" -- taken as its host, as browsers do
      if (protocol === "file:") u.pathname = dots(rest.startsWith("/") ? rest : "/" + rest);
      else return parse(protocol + "//" + rest.replace(/^\/*/, "") + u.search + u.hash);
    } else {
      u.opaque = !rest.startsWith("/");
      u.pathname = u.opaque ? rest : dots(rest);
    }
    u.pathname = u.opaque ? u.pathname : escapeIn(u.pathname, PATH_ESC);
    u.search = u.search === "?" ? "" : escapeIn(u.search, QUERY_ESC);
    u.hash = u.hash === "#" ? "" : escapeIn(u.hash, FRAG_ESC);
    return u;
  }

  // s against base (RFC 3986 5.2), as an absolute address's text
  function join(s, base) {
    s = String(s).trim();
    if (ABS.test(s)) {
      const p = ABS.exec(s)[1].toLowerCase() + ":";
      // "http:path" against an http base is relative (special schemes)
      if (!(p in SPECIAL && p === base.protocol && !s.slice(p.length).startsWith("/"))) return s;
      s = s.slice(p.length);
    }
    if (base.opaque) {
      if (s.startsWith("#")) return text(base, true) + s;
      return null;
    }
    const auth = base.hostname || base.protocol === "file:" ? "//" + authority(base) : "";
    if (s.startsWith("//") || (base.protocol in SPECIAL && s.startsWith("\\\\"))) return base.protocol + s;
    if (s === "") return text(base, true);
    if (s.startsWith("#")) return text(base, true) + s;
    if (s.startsWith("?")) return base.protocol + auth + base.pathname + s;
    if (s.startsWith("/") || (base.protocol in SPECIAL && s.startsWith("\\"))) return base.protocol + auth + s;
    const dir = base.pathname.slice(0, base.pathname.lastIndexOf("/") + 1) || "/";
    return base.protocol + auth + dir + s;
  }

  function authority(u) {
    const cred = u.username ? u.username + (u.password ? ":" + u.password : "") + "@" : "";
    return cred + u.hostname + (u.port ? ":" + u.port : "");
  }
  // the address as text (search and hash too unless bare: without hash)
  function text(u, nohash) {
    const auth = u.hostname || (u.protocol === "file:" && !u.opaque) ? "//" + authority(u) : "";
    return u.protocol + auth + u.pathname + u.search + (nohash ? "" : u.hash);
  }

  const parts = new WeakMap(); // URL -> its parts
  const linked = new WeakMap(); // URLSearchParams -> the URL it's of

  class URL {
    constructor(url, base) {
      let u;
      if (base !== undefined) {
        const b = parse(base instanceof URL ? base.href : String(base));
        if (!b) throw new TypeError("URL: not a base: " + base);
        const j = join(url instanceof URL ? url.href : String(url), b);
        u = j === null ? null : parse(j);
      } else {
        u = parse(url instanceof URL ? url.href : String(url));
      }
      if (!u) throw new TypeError("URL: not an address: " + url);
      parts.set(this, u);
      const sp = new URLSearchParams(u.search);
      linked.set(sp, this);
      Object.defineProperty(this, "searchParams", { value: sp, enumerable: true });
    }
    static canParse(url, base) {
      try { new URL(url, base); return true; } catch (e) { return false; }
    }
    static parse(url, base) {
      try { return new URL(url, base); } catch (e) { return null; }
    }
    get href() { return text(parts.get(this)); }
    set href(v) {
      const u = parse(v);
      if (!u) throw new TypeError("URL: not an address: " + v);
      parts.set(this, u);
      this.searchParams.__set(u.search);
    }
    get protocol() { return parts.get(this).protocol; }
    set protocol(v) {
      const p = String(v).replace(/:.*$/, "").toLowerCase() + ":";
      const u = parts.get(this);
      if (/^[a-z][a-z0-9+.-]*:$/.test(p) && (p in SPECIAL) === (u.protocol in SPECIAL)) {
        u.protocol = p;
        if (SPECIAL[p] === +u.port) u.port = "";
      }
    }
    get username() { return parts.get(this).username; }
    set username(v) { parts.get(this).username = encodeURIComponent(String(v)); }
    get password() { return parts.get(this).password; }
    set password(v) { parts.get(this).password = encodeURIComponent(String(v)); }
    get host() { const u = parts.get(this); return u.hostname + (u.port ? ":" + u.port : ""); }
    set host(v) {
      const m = /^([^:/?#]*)(?::(\d*))?/.exec(String(v));
      const u = parts.get(this);
      if (m && m[1] && !u.opaque) {
        u.hostname = m[1].toLowerCase();
        if (m[2] !== undefined) u.port = m[2] === "" || SPECIAL[u.protocol] === +m[2] ? "" : String(+m[2]);
      }
    }
    get hostname() { return parts.get(this).hostname; }
    set hostname(v) { const u = parts.get(this); if (!u.opaque && String(v)) u.hostname = String(v).toLowerCase(); }
    get port() { return parts.get(this).port; }
    set port(v) {
      const u = parts.get(this);
      const m = /^\d*/.exec(String(v))[0];
      if (m === "" && String(v) !== "") return;
      if (m !== "" && +m > 65535) return;
      u.port = m === "" || SPECIAL[u.protocol] === +m ? "" : String(+m);
    }
    get pathname() { return parts.get(this).pathname; }
    set pathname(v) {
      const u = parts.get(this);
      if (u.opaque) return;
      v = String(v);
      if (u.protocol in SPECIAL && !v.startsWith("/")) v = "/" + v;
      u.pathname = escapeIn(dots(v), PATH_ESC);
    }
    get search() { return parts.get(this).search; }
    set search(v) {
      v = String(v);
      const u = parts.get(this);
      u.search = v === "" || v === "?" ? "" : escapeIn(v.startsWith("?") ? v : "?" + v, QUERY_ESC);
      this.searchParams.__set(u.search);
    }
    get hash() { return parts.get(this).hash; }
    set hash(v) {
      v = String(v);
      parts.get(this).hash = v === "" || v === "#" ? "" : escapeIn(v.startsWith("#") ? v : "#" + v, FRAG_ESC);
    }
    get origin() {
      const u = parts.get(this);
      return u.protocol in SPECIAL && u.protocol !== "file:" ? u.protocol + "//" + this.host : "null";
    }
    toString() { return this.href; }
    toJSON() { return this.href; }
    // the search the params were changed to
    __search(s) { parts.get(this).search = s ? "?" + s : ""; }
  }

  // application/x-www-form-urlencoded, both ways
  const formEncode = (s) => encodeURIComponent(String(s)).replace(/[!'()~]/g,
    (c) => "%" + c.charCodeAt(0).toString(16).toUpperCase()).replace(/%20/g, "+");
  function formDecode(s) {
    s = s.replace(/\+/g, " ");
    try {
      return decodeURIComponent(s);
    } catch (e) {
      return s.replace(/%([0-9a-f]{2})/gi, (m, h) => String.fromCharCode(parseInt(h, 16)));
    }
  }

  class URLSearchParams {
    constructor(init) {
      this.__list = [];
      if (init == null) return;
      if (init instanceof URLSearchParams) this.__list = init.__list.map((p) => p.slice());
      else if (typeof init === "object" && typeof init[Symbol.iterator] === "function") {
        for (const p of init) {
          const a = Array.from(p);
          if (a.length !== 2) throw new TypeError("URLSearchParams: a pair wanted");
          this.__list.push([String(a[0]), String(a[1])]);
        }
      } else if (typeof init === "object") {
        for (const k of Object.keys(init)) this.__list.push([k, String(init[k])]);
      } else this.__set(String(init));
    }
    __set(s) {
      this.__list = [];
      for (const kv of s.replace(/^\?/, "").split("&")) {
        if (!kv) continue;
        const i = kv.indexOf("=");
        this.__list.push(i >= 0 ? [formDecode(kv.slice(0, i)), formDecode(kv.slice(i + 1))]
          : [formDecode(kv), ""]);
      }
    }
    __changed() {
      const u = linked.get(this);
      if (u) u.__search(this.toString());
    }
    get size() { return this.__list.length; }
    append(k, v) { this.__list.push([String(k), String(v)]); this.__changed(); }
    delete(k, v) {
      k = String(k);
      this.__list = this.__list.filter((p) => p[0] !== k || (v !== undefined && p[1] !== String(v)));
      this.__changed();
    }
    get(k) { const p = this.__list.find((p) => p[0] === String(k)); return p ? p[1] : null; }
    getAll(k) { return this.__list.filter((p) => p[0] === String(k)).map((p) => p[1]); }
    has(k, v) { return this.__list.some((p) => p[0] === String(k) && (v === undefined || p[1] === String(v))); }
    set(k, v) {
      k = String(k);
      const i = this.__list.findIndex((p) => p[0] === k);
      if (i < 0) this.__list.push([k, String(v)]);
      else {
        this.__list[i][1] = String(v);
        this.__list = this.__list.filter((p, j) => j <= i || p[0] !== k);
      }
      this.__changed();
    }
    sort() {
      this.__list = this.__list.map((p, i) => [p, i])
        .sort((a, b) => (a[0][0] < b[0][0] ? -1 : a[0][0] > b[0][0] ? 1 : a[1] - b[1])).map((x) => x[0]);
      this.__changed();
    }
    forEach(fn, self) { for (const [k, v] of this.__list.slice()) fn.call(self, v, k, this); }
    keys() { return this.__list.map((p) => p[0])[Symbol.iterator](); }
    values() { return this.__list.map((p) => p[1])[Symbol.iterator](); }
    entries() { return this.__list.map((p) => p.slice())[Symbol.iterator](); }
    [Symbol.iterator]() { return this.entries(); }
    toString() { return this.__list.map(([k, v]) => formEncode(k) + "=" + formEncode(v)).join("&"); }
  }

  // --- requests ---

  class Headers {
    constructor(init) {
      this.__m = new Map(); // lower-case name -> value
      if (init instanceof Headers) init.forEach((v, k) => this.append(k, v));
      else if (init && typeof init[Symbol.iterator] === "function") for (const [k, v] of init) this.append(k, v);
      else if (init && typeof init === "object") for (const k of Object.keys(init)) this.append(k, init[k]);
    }
    append(k, v) {
      k = String(k).toLowerCase();
      v = String(v).trim();
      const was = this.__m.get(k);
      this.__m.set(k, was === undefined ? v : was + ", " + v);
    }
    set(k, v) { this.__m.set(String(k).toLowerCase(), String(v).trim()); }
    get(k) { const v = this.__m.get(String(k).toLowerCase()); return v === undefined ? null : v; }
    has(k) { return this.__m.has(String(k).toLowerCase()); }
    delete(k) { this.__m.delete(String(k).toLowerCase()); }
    forEach(fn, self) { for (const [k, v] of this.entries()) fn.call(self, v, k, this); }
    keys() { return [...this.__m.keys()].sort()[Symbol.iterator](); }
    values() { return [...this.keys()].map((k) => this.__m.get(k))[Symbol.iterator](); }
    entries() { return [...this.keys()].map((k) => [k, this.__m.get(k)])[Symbol.iterator](); }
    [Symbol.iterator]() { return this.entries(); }
    // as the host takes them: "Name: value\n" lines
    __lines() { return [...this.__m].map(([k, v]) => k + ": " + v.replace(/[\r\n]/g, " ") + "\n").join(""); }
  }

  const REASONS = { 200: "OK", 201: "Created", 202: "Accepted", 204: "No Content",
    301: "Moved Permanently", 302: "Found", 303: "See Other", 304: "Not Modified",
    307: "Temporary Redirect", 308: "Permanent Redirect", 400: "Bad Request",
    401: "Unauthorized", 403: "Forbidden", 404: "Not Found", 405: "Method Not Allowed",
    409: "Conflict", 410: "Gone", 422: "Unprocessable Content", 429: "Too Many Requests",
    500: "Internal Server Error", 502: "Bad Gateway", 503: "Service Unavailable",
    504: "Gateway Timeout" };

  class Response {
    constructor(body, init) {
      init = init || {};
      this.__body = body == null ? "" : String(body);
      this.status = init.status === undefined ? 200 : init.status;
      this.statusText = init.statusText === undefined ? REASONS[this.status] || "" : String(init.statusText);
      this.headers = init.headers instanceof Headers ? init.headers : new Headers(init.headers);
      this.url = init.url || "";
      this.redirected = !!init.redirected;
      this.type = init.type || "default";
      this.bodyUsed = false;
    }
    get ok() { return this.status >= 200 && this.status < 300; }
    __take() {
      if (this.bodyUsed) return Promise.reject(new TypeError("the body was read already"));
      this.bodyUsed = true;
      return Promise.resolve(this.__body);
    }
    text() { return this.__take(); }
    json() { return this.__take().then((t) => JSON.parse(t)); }
    blob() {
      return this.__take().then((t) => new Blob([t], { type: this.headers.get("content-type") || "" }));
    }
    clone() {
      if (this.bodyUsed) throw new TypeError("the body was read already");
      return new Response(this.__body, this);
    }
    static json(data, init) {
      const r = new Response(JSON.stringify(data), init);
      if (!r.headers.has("content-type")) r.headers.set("content-type", "application/json");
      return r;
    }
    static error() { return new Response("", { status: 0, statusText: "", type: "error" }); }
  }

  class Request {
    constructor(input, init) {
      init = init || {};
      const from = input instanceof Request ? input : null;
      this.url = from ? from.url : new URL(String(input), H.address()).href;
      this.method = String(init.method || (from && from.method) || "GET").toUpperCase();
      this.headers = new Headers(init.headers || (from && from.headers));
      this.__body = init.body !== undefined ? init.body : from ? from.__body : null;
      this.signal = init.signal || (from && from.signal) || null;
      this.credentials = init.credentials || "same-origin";
      this.mode = init.mode || "cors";
    }
    clone() { return new Request(this); }
  }

  class AbortSignal extends EventTarget {
    constructor() { super(); this.aborted = false; this.reason = undefined; }
    throwIfAborted() { if (this.aborted) throw this.reason; }
    static abort(reason) { const c = new AbortController(); c.abort(reason); return c.signal; }
    static timeout(ms) {
      const c = new AbortController();
      setTimeout(() => c.abort(new DOMException("timed out", "TimeoutError")), ms);
      return c.signal;
    }
  }
  Object.defineProperty(AbortSignal.prototype, "onabort", {
    get() { return this.__onabort || null; },
    set(fn) {
      if (this.__onabort) this.removeEventListener("abort", this.__onabort);
      this.__onabort = typeof fn === "function" ? fn : null;
      if (this.__onabort) this.addEventListener("abort", this.__onabort);
    },
  });
  class AbortController {
    constructor() { this.signal = new AbortSignal(); }
    abort(reason) {
      const s = this.signal;
      if (s.aborted) return;
      s.aborted = true;
      s.reason = reason === undefined ? new DOMException("aborted", "AbortError") : reason;
      s.dispatchEvent(new Event("abort"));
    }
  }
  class DOMException extends Error {
    constructor(message, name) { super(message); this.name = name || "Error"; }
  }

  // Blob and File hold text (the host's bodies are strings: UTF-8 on the
  // wire), enough for a FormData's file part and a body sent as one
  class Blob {
    constructor(parts, opts) {
      let t = "";
      for (const p of parts || []) t += p instanceof Blob ? p.__text : String(p);
      this.__text = t;
      this.type = opts && opts.type ? String(opts.type).toLowerCase() : "";
    }
    // its UTF-8 bytes
    get size() {
      let n = 0;
      for (const ch of this.__text) {
        const c = ch.codePointAt(0);
        n += c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
      }
      return n;
    }
    text() { return Promise.resolve(this.__text); }
    slice(a, b, type) { return new Blob([this.__text.slice(a, b)], { type: type || "" }); }
  }
  class File extends Blob {
    constructor(parts, name, opts) {
      super(parts, opts);
      this.name = String(name);
      this.lastModified = opts && opts.lastModified !== undefined ? +opts.lastModified : Date.now();
    }
  }

  class FormData {
    constructor(form) {
      this.__list = [];
      if (!form || !form.querySelectorAll) return;
      for (const el of form.querySelectorAll("input, select, textarea")) {
        const name = el.getAttribute("name");
        if (!name || el.hasAttribute("disabled")) continue;
        const tag = el.localName, type = (el.getAttribute("type") || "").toLowerCase();
        if (tag === "input" && ["submit", "button", "reset", "image", "file"].includes(type)) continue;
        if (tag === "input" && (type === "checkbox" || type === "radio")) {
          if (el.checked) this.__list.push([name, el.getAttribute("value") ?? "on"]);
        } else if (tag === "select") {
          const chosen = [...el.querySelectorAll("option")].filter((o) => o.selected);
          for (const o of chosen.length || el.hasAttribute("multiple") ? chosen
            : [el.querySelector("option")].filter(Boolean)) this.__list.push([name, o.value]);
        } else this.__list.push([name, String(el.value ?? "")]);
      }
    }
    // a Blob's value is a File (its name "blob" unless given)
    static __value(v, name) {
      if (!(v instanceof Blob)) return String(v);
      if (name !== undefined || !(v instanceof File)) {
        return new File([v], name !== undefined ? String(name) : "blob", { type: v.type });
      }
      return v;
    }
    append(k, v, name) { this.__list.push([String(k), FormData.__value(v, name)]); }
    delete(k) { this.__list = this.__list.filter((p) => p[0] !== String(k)); }
    get(k) { const p = this.__list.find((p) => p[0] === String(k)); return p ? p[1] : null; }
    getAll(k) { return this.__list.filter((p) => p[0] === String(k)).map((p) => p[1]); }
    has(k) { return this.__list.some((p) => p[0] === String(k)); }
    set(k, v, name) {
      const i = this.__list.findIndex((p) => p[0] === String(k));
      const e = [String(k), FormData.__value(v, name)];
      this.delete(k);
      if (i < 0) this.__list.push(e);
      else this.__list.splice(i, 0, e);
    }
    forEach(fn, self) { for (const [k, v] of this.__list.slice()) fn.call(self, v, k, this); }
    keys() { return this.__list.map((p) => p[0])[Symbol.iterator](); }
    values() { return this.__list.map((p) => p[1])[Symbol.iterator](); }
    entries() { return this.__list.map((p) => p.slice())[Symbol.iterator](); }
    [Symbol.iterator]() { return this.entries(); }
  }

  // a FormData as multipart/form-data (RFC 7578), as browsers send one:
  // its text and the boundary
  let nboundary = 0;
  function multipart(fd) {
    const boundary = "----ctuiweb" + Date.now().toString(16) + (++nboundary).toString(16) +
      Math.random().toString(16).slice(2, 10);
    const esc = (n) => n.replace(/\r\n|\r|\n/g, "\r\n").replace(/"/g, "%22")
      .replace(/\r/g, "%0D").replace(/\n/g, "%0A");
    let out = "";
    for (const [k, v] of fd.__list) {
      out += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + esc(k) + "\"";
      if (v instanceof File) {
        out += "; filename=\"" + esc(v.name) + "\"\r\nContent-Type: " +
          (v.type || "application/octet-stream") + "\r\n\r\n" + v.__text + "\r\n";
      } else {
        out += "\r\n\r\n" + v.replace(/\r\n|\r|\n/g, "\r\n") + "\r\n";
      }
    }
    return [out + "--" + boundary + "--\r\n", boundary];
  }

  // (form.submit()'s too: prelude.js)
  Object.defineProperty(FormData, "__multipart", { value: multipart });

  // a body as the host sends it: its text and the type it implies
  function bodyOf(b) {
    if (b == null) return [null, null];
    if (b instanceof URLSearchParams) return [b.toString(), "application/x-www-form-urlencoded;charset=UTF-8"];
    if (b instanceof FormData) {
      const [text, boundary] = multipart(b);
      return [text, "multipart/form-data; boundary=" + boundary];
    }
    if (b instanceof Blob) return [b.__text, b.type || null];
    return [String(b), "text/plain;charset=UTF-8"];
  }

  // a reply's header lines as Headers (none: only its type)
  function headersOf(lines, type) {
    const h = new Headers();
    if (lines == null) {
      if (type) h.set("content-type", type);
      return h;
    }
    for (const l of String(lines).split("\n")) {
      const c = l.indexOf(":");
      if (c > 0) h.append(l.slice(0, c).trim(), l.slice(c + 1).replace(/\r$/, ""));
    }
    return h;
  }

  // the requests on their way: cookie -> what hears the answer
  const waiting = new Map();
  let rcookies = 0;
  globalThis.__answer = function (c, status, type, body, url, err, headers) {
    const f = waiting.get(c);
    if (!f) return;
    waiting.delete(c);
    f(status, type, body, url, err, headersOf(headers, type));
  };
  // a request sent (heard(status, type, body, url, err, headers) once
  // answered),
  // its cookie; 0 refused (heard() never called)
  function send(method, url, headers, body, heard) {
    const c = ++rcookies;
    waiting.set(c, heard);
    if (H.request(method, url, headers, body, c) !== 0) {
      waiting.delete(c);
      return 0;
    }
    return c;
  }
  function drop(c) {
    if (c && waiting.delete(c)) H.abort(c);
  }

  function fetch(input, init) {
    return new Promise((resolve, reject) => {
      let req;
      try {
        req = new Request(input, init);
      } catch (e) {
        reject(new TypeError("fetch: " + e.message));
        return;
      }
      const signal = req.signal;
      if (signal && signal.aborted) { reject(signal.reason); return; }
      const [body, type] = bodyOf(req.__body);
      if (type && !req.headers.has("content-type")) req.headers.set("content-type", type);
      const c = send(req.method, req.url, req.headers.__lines(), body, (status, ctype, text, url, err, headers) => {
        if (!status) { reject(new TypeError("Failed to fetch" + (err ? ": " + err : ""))); return; }
        resolve(new Response(req.method === "HEAD" ? "" : text,
          { status, headers, url, redirected: url !== req.url, type: "basic" }));
      });
      if (!c) {
        // as a browser: a network error, after the call returned
        Promise.resolve().then(() => reject(new TypeError("Failed to fetch: refused")));
        return;
      }
      if (signal) signal.addEventListener("abort", () => { drop(c); reject(signal.reason); }, { once: true });
    });
  }

  const UNSENT = 0, OPENED = 1, HEADERS_RECEIVED = 2, LOADING = 3, DONE = 4;
  class ProgressEvent extends Event {
    constructor(type, init) {
      super(type, init);
      init = init || {};
      this.lengthComputable = !!init.lengthComputable;
      this.loaded = init.loaded || 0;
      this.total = init.total || 0;
    }
  }

  class XMLHttpRequest extends EventTarget {
    constructor() {
      super();
      this.readyState = UNSENT;
      this.status = 0;
      this.statusText = "";
      this.responseText = "";
      this.responseURL = "";
      this.responseType = "";
      this.timeout = 0;
      this.withCredentials = false;
      this.upload = new EventTarget();
      this.__got = new Headers();
      this.__c = 0;
      this.__sync = false;
    }
    open(method, url, async) {
      this.abort();
      this.__method = String(method).toUpperCase();
      this.__url = new URL(String(url), H.address()).href;
      this.__headers = new Headers();
      this.__sync = async === false;
      this.status = 0;
      this.statusText = "";
      this.responseText = "";
      this.responseURL = "";
      this.__got = new Headers();
      this.__state(OPENED);
    }
    setRequestHeader(k, v) {
      if (this.readyState !== OPENED) throw new DOMException("not opened", "InvalidStateError");
      this.__headers.append(k, v);
    }
    send(body) {
      if (this.readyState !== OPENED) throw new DOMException("not opened", "InvalidStateError");
      const [b, type] = this.__method === "GET" || this.__method === "HEAD" ? [null, null] : bodyOf(body);
      if (type && !this.__headers.has("content-type")) this.__headers.set("content-type", type);
      if (!this.__sync) this.__fire("loadstart");
      let failed = false;
      this.__c = send(this.__method, this.__url, this.__headers.__lines(), b, (status, ctype, text, url, err, headers) => {
        this.__c = 0;
        if (!status) { failed = true; this.__fail("error"); return; }
        this.status = status;
        this.statusText = REASONS[status] || "";
        this.responseURL = url;
        this.__got = headers;
        this.__state(HEADERS_RECEIVED);
        this.__state(LOADING);
        this.responseText = this.__method === "HEAD" ? "" : text;
        this.__state(DONE);
        this.__fire("load");
        this.__fire("loadend");
      });
      if (this.__sync) {
        // the app stands still till it's answered (the host's cap), as a
        // browser's tab does
        if (this.__c && H.wait(this.__c, 10000) !== 1) {
          drop(this.__c);
          this.__c = 0;
          failed = true;
          this.__fail("timeout");
        } else if (!this.__c && this.readyState !== DONE) {
          failed = true;
          this.__fail("error");
        }
        if (failed) throw new DOMException("the request failed", "NetworkError");
        return;
      }
      if (!this.__c) Promise.resolve().then(() => this.__fail("error"));
    }
    abort() {
      if (this.__c) {
        drop(this.__c);
        this.__c = 0;
        this.__fail("abort");
      }
      this.readyState = UNSENT;
    }
    get response() {
      if (this.readyState !== DONE) return this.responseType === "" || this.responseType === "text" ? this.responseText : null;
      if (this.responseType === "json") {
        try { return JSON.parse(this.responseText); } catch (e) { return null; }
      }
      return this.responseType === "" || this.responseType === "text" ? this.responseText : null;
    }
    getResponseHeader(k) {
      return this.readyState >= HEADERS_RECEIVED ? this.__got.get(k) : null;
    }
    getAllResponseHeaders() {
      if (this.readyState < HEADERS_RECEIVED) return "";
      let out = "";
      this.__got.forEach((v, k) => { out += k + ": " + v + "\r\n"; });
      return out;
    }
    overrideMimeType() {}
    __state(s) {
      this.readyState = s;
      this.__fire("readystatechange");
    }
    __fail(type) {
      this.status = 0;
      this.responseText = "";
      this.__state(DONE);
      this.__fire(type);
      this.__fire("loadend");
    }
    __fire(type) {
      const ev = type === "readystatechange" ? new Event(type) : new ProgressEvent(type);
      const on = this["on" + type];
      if (typeof on === "function") {
        try {
          on.call(this, ev);
        } catch (e) {
          console.error(e && e.stack ? e + "\n" + e.stack : String(e));
        }
      }
      this.dispatchEvent(ev);
    }
  }
  for (const [k, v] of Object.entries({ UNSENT, OPENED, HEADERS_RECEIVED, LOADING, DONE })) {
    XMLHttpRequest[k] = v;
    XMLHttpRequest.prototype[k] = v;
  }
  for (const t of ["readystatechange", "loadstart", "load", "loadend", "error", "abort", "timeout", "progress"]) {
    // a plain property each (__fire calls it): EventTarget's on... setter
    // would keep one handler for all of them on the prototype
    Object.defineProperty(XMLHttpRequest.prototype, "on" + t,
      { value: null, writable: true, configurable: true });
  }

  return { URL, URLSearchParams, Headers, Request, Response, fetch, XMLHttpRequest,
    FormData, Blob, File, AbortController, AbortSignal, DOMException, ProgressEvent };
};
