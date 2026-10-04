// The page as a script sees it (jsdom.c runs this first in every engine):
// document, elements and text, events, timers, storage, dialogs, console,
// on top of __host's natives (the host's table, plugin.h). What's here is
// the SCP wiki frames' subset (notes/scp-wiki.md): the tree and its
// writes, classList / style / dataset, events, timers, localStorage and
// alert / confirm / prompt. Nodes are host numbers; one object each.
"use strict";
(function () {
  const H = globalThis.__host;
  delete globalThis.__host;
  const ELEMENT = 1, TEXT = 3, DOCUMENT = 9;
  const PARENT = 0, FIRST = 1, LAST = 2, NEXT = 3, PREV = 4;

  const objs = new Map(); // host number -> its object
  function wrap(k) {
    if (!k) return null;
    let o = objs.get(k);
    if (o) return o;
    const kind = H.kind(k);
    o = kind === DOCUMENT ? new Document(k)
      : kind === TEXT ? new Text(k)
      : kind === ELEMENT ? new Element(k) : null;
    if (o) objs.set(k, o);
    return o;
  }
  const num = (o) => (o && o.__k) || 0;
  const kebab = (s) => s.replace(/[A-Z]/g, (c) => "-" + c.toLowerCase());
  const camel = (s) => s.replace(/-([a-z])/g, (_, c) => c.toUpperCase());

  // --- events ---

  // listeners kept here; the host told once per node and type, by cookie
  const ears = new Map(); // "k type" -> {cookie, fns: [{fn, once}]}
  const byCookie = new Map(); // cookie -> {k, type, fns}
  let cookies = 0;

  class Event {
    constructor(type, init) {
      init = init || {};
      this.type = String(type);
      this.bubbles = !!init.bubbles;
      this.cancelable = init.cancelable !== false;
      this.defaultPrevented = false;
      this.target = null;
      this.currentTarget = null;
      this.timeStamp = Date.now();
      this.__stop = false;
      this.isTrusted = false;
    }
    preventDefault() { if (this.cancelable) this.defaultPrevented = true; }
    stopPropagation() { this.__stop = true; }
    stopImmediatePropagation() { this.__stop = true; this.__now = true; }
    get returnValue() { return !this.defaultPrevented; }
    set returnValue(v) { if (!v) this.preventDefault(); }
  }
  class CustomEvent extends Event {
    constructor(type, init) { super(type, init); this.detail = (init || {}).detail ?? null; }
  }
  class KeyboardEvent extends Event {
    constructor(type, init) { super(type, init); this.key = (init || {}).key || ""; }
  }
  class MouseEvent extends Event {}
  class FocusEvent extends Event {
    constructor(type, init) { super(type, init); this.relatedTarget = (init || {}).relatedTarget || null; }
  }
  class HashChangeEvent extends Event {
    constructor(type, init) {
      super(type, init);
      this.oldURL = (init || {}).oldURL || "";
      this.newURL = (init || {}).newURL || "";
    }
  }
  class InputEvent extends Event {}

  // the listeners on o for ev, as the event is at o
  function call(o, list, ev) {
    for (const l of list.slice()) {
      if (l.once) {
        const i = list.indexOf(l);
        if (i >= 0) list.splice(i, 1);
      }
      try {
        const r = typeof l.fn === "function" ? l.fn.call(o, ev)
          : l.fn && typeof l.fn.handleEvent === "function"
            ? l.fn.handleEvent(ev) : undefined;
        if (r === false && l.attr) ev.preventDefault();
      } catch (e) {
        console.error(e && e.stack ? e + "\n" + e.stack : String(e));
      }
      if (ev.__now) break;
    }
  }

  class EventTarget {
    addEventListener(type, fn, opts) {
      if (!fn) return;
      type = String(type);
      const k = num(this);
      const key = k + " " + type;
      let e = ears.get(key);
      if (!e) {
        e = { k, type, fns: [], cookie: ++cookies };
        ears.set(key, e);
        byCookie.set(e.cookie, e);
        if (k) H.listen(k, type, e.cookie);
      }
      if (!e.fns.some((l) => l.fn === fn)) {
        e.fns.push({ fn, once: !!(opts && typeof opts === "object" && opts.once) });
      }
    }
    removeEventListener(type, fn) {
      const e = ears.get(num(this) + " " + String(type));
      if (!e) return;
      e.fns = e.fns.filter((l) => l.fn !== fn);
    }
    // a script's own event: up the tree from here, through the script's
    // listeners (the host's default actions don't follow)
    dispatchEvent(ev) {
      ev.target = this;
      for (let o = this; o && !ev.__stop;) {
        ev.currentTarget = o;
        const e = ears.get(num(o) + " " + ev.type);
        if (e) call(o, e.fns, ev);
        if (!ev.bubbles || o === win) break;
        o = o === document ? win : o.parentNode;
      }
      return !ev.defaultPrevented;
    }
  }

  // what doesn't go up the tree (the host's tree knows the same)
  const FLAT = new Set(["focus", "blur", "load", "unload", "scroll",
    "mouseenter", "mouseleave"]);

  // the host heard an event a listener of ours is on
  globalThis.__hear = function (cookie, type, target, current, key) {
    const e = byCookie.get(cookie);
    if (!e) return 0;
    const bubbles = !FLAT.has(type);
    const ev = type === "keydown" || type === "keyup" || type === "keypress"
      ? new KeyboardEvent(type, { bubbles, key: key || "" })
      : type === "focus" || type === "blur" || type === "focusin" || type === "focusout"
        ? new FocusEvent(type, { bubbles })
        : new Event(type, { bubbles });
    ev.isTrusted = true;
    ev.target = wrap(target);
    ev.currentTarget = wrap(current);
    call(ev.currentTarget, e.fns, ev);
    return (ev.defaultPrevented ? 1 : 0) | (ev.__stop ? 2 : 0);
  };

  // --- nodes ---

  class Node extends EventTarget {
    constructor(k) { super(); Object.defineProperty(this, "__k", { value: k }); }
    get nodeType() { return H.kind(this.__k); }
    get parentNode() { return wrap(H.rel(this.__k, PARENT)); }
    get parentElement() {
      const p = this.parentNode;
      return p && p.nodeType === ELEMENT ? p : null;
    }
    get firstChild() { return wrap(H.rel(this.__k, FIRST)); }
    get lastChild() { return wrap(H.rel(this.__k, LAST)); }
    get nextSibling() { return wrap(H.rel(this.__k, NEXT)); }
    get previousSibling() { return wrap(H.rel(this.__k, PREV)); }
    get childNodes() {
      const out = [];
      for (let c = H.rel(this.__k, FIRST); c; c = H.rel(c, NEXT)) out.push(wrap(c));
      return out;
    }
    hasChildNodes() { return !!H.rel(this.__k, FIRST); }
    get ownerDocument() { return document; }
    get isConnected() {
      let o = this;
      while (o.parentNode) o = o.parentNode;
      return o === document;
    }
    get textContent() { return H.text(this.__k) ?? ""; }
    set textContent(v) { H.setText(this.__k, v == null ? "" : String(v)); }
    get nodeValue() { return this.nodeType === TEXT ? this.textContent : null; }
    set nodeValue(v) { if (this.nodeType === TEXT) this.textContent = v; }
    appendChild(c) {
      if (!H.insert(num(c), this.__k, 0)) throw new Error("appendChild: can't put it there");
      return c;
    }
    append(...cs) {
      for (const c of cs) this.appendChild(c instanceof Node ? c : document.createTextNode(String(c)));
    }
    prepend(...cs) {
      const first = this.firstChild;
      for (const c of cs) this.insertBefore(c instanceof Node ? c : document.createTextNode(String(c)), first);
    }
    insertBefore(c, ref) {
      if (!H.insert(num(c), this.__k, num(ref))) throw new Error("insertBefore: can't put it there");
      return c;
    }
    removeChild(c) {
      if (!c || c.parentNode !== this) throw new Error("removeChild: not a child");
      H.remove(num(c));
      return c;
    }
    replaceChild(n, old) {
      this.insertBefore(n, old);
      return this.removeChild(old);
    }
    remove() { if (this.parentNode) H.remove(this.__k); }
    contains(o) {
      for (; o; o = o.parentNode) if (o === this) return true;
      return false;
    }
    cloneNode(deep) {
      if (this.nodeType === TEXT) return document.createTextNode(this.textContent);
      const tmp = document.createElement("div");
      tmp.innerHTML = this.outerHTML;
      const c = tmp.firstChild;
      if (!deep && c) while (c.firstChild) c.removeChild(c.firstChild);
      return c ? (c.remove(), c) : null;
    }
  }

  class Text extends Node {
    get nodeName() { return "#text"; }
    get data() { return this.textContent; }
    set data(v) { this.textContent = v; }
    get length() { return this.textContent.length; }
  }

  // a space-separated attribute as a list (classList)
  function tokens(el, attr) {
    const get = () => (el.getAttribute(attr) || "").split(/\s+/).filter(Boolean);
    const put = (a) => el.setAttribute(attr, a.join(" "));
    return {
      add(...ts) { const a = get(); for (const t of ts) if (!a.includes(t)) a.push(t); put(a); },
      remove(...ts) { put(get().filter((t) => !ts.includes(t))); },
      toggle(t, force) {
        const on = get().includes(t);
        const want = force === undefined ? !on : !!force;
        if (want !== on) want ? this.add(t) : this.remove(t);
        return want;
      },
      contains(t) { return get().includes(t); },
      replace(a, b) { const l = get(); const i = l.indexOf(a); if (i < 0) return false; l[i] = b; put(l); return true; },
      item(i) { return get()[i] ?? null; },
      get length() { return get().length; },
      get value() { return get().join(" "); },
      set value(v) { el.setAttribute(attr, String(v)); },
      forEach(f) { get().forEach(f); },
      toString() { return get().join(" "); },
      [Symbol.iterator]() { return get()[Symbol.iterator](); },
    };
  }

  // the style attribute as an object: el.style.display = "none"
  function styles(el) {
    const read = () => {
      const m = new Map();
      for (const d of (el.getAttribute("style") || "").split(";")) {
        const i = d.indexOf(":");
        if (i > 0) m.set(d.slice(0, i).trim().toLowerCase(), d.slice(i + 1).trim());
      }
      return m;
    };
    const write = (m) => {
      const s = [...m].map(([k, v]) => k + ": " + v).join("; ");
      s ? el.setAttribute("style", s) : el.removeAttribute("style");
    };
    const api = {
      getPropertyValue(p) { return read().get(p.toLowerCase()) ?? ""; },
      setProperty(p, v) {
        const m = read();
        p = p.toLowerCase();
        v == null || v === "" ? m.delete(p) : m.set(p, String(v));
        write(m);
      },
      removeProperty(p) { const m = read(); const v = m.get(p) ?? ""; m.delete(p); write(m); return v; },
      get cssText() { return el.getAttribute("style") || ""; },
      set cssText(v) { el.setAttribute("style", String(v)); },
    };
    return new Proxy(api, {
      get(t, p) {
        if (typeof p !== "string" || p in t) return t[p];
        return t.getPropertyValue(kebab(p));
      },
      set(t, p, v) {
        if (p === "cssText") { t.cssText = v; return true; }
        t.setProperty(kebab(String(p)), v);
        return true;
      },
    });
  }

  function dataset(el) {
    return new Proxy({}, {
      get(_, p) { return typeof p === "string" ? el.getAttribute("data-" + kebab(p)) ?? undefined : undefined; },
      set(_, p, v) { el.setAttribute("data-" + kebab(String(p)), String(v)); return true; },
      deleteProperty(_, p) { el.removeAttribute("data-" + kebab(String(p))); return true; },
      has(_, p) { return el.hasAttribute("data-" + kebab(String(p))); },
    });
  }

  const BOOLS = ["checked", "disabled", "hidden", "selected", "required", "readOnly", "multiple", "open"];
  const STRS = ["id", "name", "type", "title", "lang", "placeholder", "alt", "rel", "target", "action", "method"];
  const URLS = ["href", "src"];

  class Element extends Node {
    get tagName() { return (H.name(this.__k) || "").toUpperCase(); }
    get nodeName() { return this.tagName; }
    get localName() { return H.name(this.__k) || ""; }
    getAttribute(n) { return H.attr(this.__k, String(n).toLowerCase()); }
    setAttribute(n, v) { H.setAttr(this.__k, String(n).toLowerCase(), String(v)); }
    removeAttribute(n) { H.setAttr(this.__k, String(n).toLowerCase(), null); }
    hasAttribute(n) { return H.attr(this.__k, String(n).toLowerCase()) !== null; }
    toggleAttribute(n, force) {
      const on = this.hasAttribute(n);
      const want = force === undefined ? !on : !!force;
      if (want !== on) want ? this.setAttribute(n, "") : this.removeAttribute(n);
      return want;
    }
    getAttributeNames() { return H.attrNames(this.__k); }
    get attributes() { return this.getAttributeNames().map((name) => ({ name, value: this.getAttribute(name) })); }
    get className() { return this.getAttribute("class") || ""; }
    set className(v) { this.setAttribute("class", v); }
    get classList() { return tokens(this, "class"); }
    get style() { return styles(this); }
    set style(v) { this.setAttribute("style", v); }
    get dataset() { return dataset(this); }
    get innerHTML() { return H.html(this.__k) ?? ""; }
    set innerHTML(v) { H.setHtml(this.__k, v == null ? "" : String(v)); }
    get outerHTML() {
      const n = this.localName;
      const a = this.getAttributeNames().map((k) =>
        " " + k + '="' + (this.getAttribute(k) || "").replace(/&/g, "&amp;").replace(/"/g, "&quot;") + '"').join("");
      return "<" + n + a + ">" + this.innerHTML + "</" + n + ">";
    }
    get innerText() { return this.textContent; }
    set innerText(v) { this.textContent = v; }
    get children() { return this.childNodes.filter((c) => c.nodeType === ELEMENT); }
    get childElementCount() { return this.children.length; }
    get firstElementChild() { return this.children[0] || null; }
    get lastElementChild() { const c = this.children; return c[c.length - 1] || null; }
    get nextElementSibling() {
      for (let o = this.nextSibling; o; o = o.nextSibling) if (o.nodeType === ELEMENT) return o;
      return null;
    }
    get previousElementSibling() {
      for (let o = this.previousSibling; o; o = o.previousSibling) if (o.nodeType === ELEMENT) return o;
      return null;
    }
    querySelectorAll(s) {
      const r = H.query(this.__k, String(s), 0);
      if (r === null) throw new SyntaxError("'" + s + "' is not a valid selector");
      return r.map(wrap);
    }
    querySelector(s) {
      const r = H.query(this.__k, String(s), 1);
      if (r === null) throw new SyntaxError("'" + s + "' is not a valid selector");
      return r.length ? wrap(r[0]) : null;
    }
    getElementsByTagName(t) { return this.querySelectorAll(t === "*" ? "*" : CSS.escape(String(t))); }
    getElementsByClassName(c) {
      const sel = String(c).split(/\s+/).filter(Boolean).map((x) => "." + CSS.escape(x)).join("");
      return sel ? this.querySelectorAll(sel) : [];
    }
    matches(s) { return document.querySelectorAll(s).includes(this); }
    closest(s) {
      const all = document.querySelectorAll(s);
      for (let o = this; o && o.nodeType === ELEMENT; o = o.parentNode) if (all.includes(o)) return o;
      return null;
    }
    // form controls
    get value() {
      if (this.localName === "textarea") return this.getAttribute("value") ?? this.textContent;
      if (this.localName === "select") {
        const o = this.querySelector("option[selected]") || this.querySelector("option");
        return o ? o.value : "";
      }
      if (this.localName === "option") return this.getAttribute("value") ?? this.textContent.trim();
      return this.getAttribute("value") ?? "";
    }
    set value(v) { this.setAttribute("value", v == null ? "" : String(v)); }
    get form() { return this.closest("form"); }
    focus() {}
    blur() {}
    click() { this.dispatchEvent(new MouseEvent("click", { bubbles: true })); }
    submit() {}
    reset() {}
    insertAdjacentHTML(where, html) {
      const t = document.createElement("div");
      t.innerHTML = html;
      const kids = t.childNodes;
      const w = String(where).toLowerCase();
      for (const c of kids) {
        if (w === "beforebegin") this.parentNode.insertBefore(c, this);
        else if (w === "afterbegin") this.insertBefore(c, this.firstChild);
        else if (w === "beforeend") this.appendChild(c);
        else if (w === "afterend") this.parentNode.insertBefore(c, this.nextSibling);
      }
    }
    getBoundingClientRect() { return { x: 0, y: 0, top: 0, left: 0, right: 0, bottom: 0, width: 0, height: 0 }; }
    get offsetWidth() { return 0; }
    get offsetHeight() { return 0; }
    get clientWidth() { return 0; }
    get clientHeight() { return 0; }
    scrollIntoView() {}
  }
  // the DOM's node types, on Node and on every node (node.TEXT_NODE)
  const TYPES = { ELEMENT_NODE: 1, ATTRIBUTE_NODE: 2, TEXT_NODE: 3,
    CDATA_SECTION_NODE: 4, PROCESSING_INSTRUCTION_NODE: 7, COMMENT_NODE: 8,
    DOCUMENT_NODE: 9, DOCUMENT_TYPE_NODE: 10, DOCUMENT_FRAGMENT_NODE: 11 };
  for (const [k, v] of Object.entries(TYPES)) {
    Object.defineProperty(Node, k, { value: v, enumerable: true });
    Object.defineProperty(Node.prototype, k, { value: v, enumerable: true });
  }
  for (const b of BOOLS) {
    const a = b.toLowerCase();
    Object.defineProperty(Element.prototype, b, {
      get() { return this.hasAttribute(a); },
      set(v) { v ? this.setAttribute(a, "") : this.removeAttribute(a); },
    });
  }
  for (const s of STRS) {
    Object.defineProperty(Element.prototype, s, {
      get() { return this.getAttribute(s) ?? (s === "type" && this.localName === "input" ? "text" : ""); },
      set(v) { this.setAttribute(s, v); },
    });
  }
  for (const u of URLS) {
    Object.defineProperty(Element.prototype, u, {
      get() { return this.getAttribute(u) ?? ""; },
      set(v) { this.setAttribute(u, v); },
    });
  }
  // onclick = fn, and the page's own onclick="..." attributes
  const ONS = ["click", "dblclick", "input", "change", "submit", "keydown", "keyup", "keypress",
    "focus", "blur", "load", "hashchange", "mouseover", "mouseout", "mousedown", "mouseup"];
  for (const t of ONS) {
    Object.defineProperty(EventTarget.prototype, "on" + t, {
      get() { return (this.__on || {})[t] || null; },
      set(fn) {
        this.__on = this.__on || {};
        if (this.__on[t]) this.removeEventListener(t, this.__on[t].__ear);
        this.__on[t] = typeof fn === "function" ? fn : null;
        if (this.__on[t]) {
          const self = this, f = this.__on[t];
          const ear = function (ev) { return f.call(self, ev); };
          f.__ear = ear;
          this.addEventListener(t, ear);
          const e = ears.get(num(this) + " " + t);
          if (e) e.fns.find((l) => l.fn === ear).attr = true;
        }
      },
    });
  }

  class Document extends Node {
    get nodeName() { return "#document"; }
    get documentElement() { return this.querySelector("html") || this.firstElementChild; }
    get firstElementChild() {
      for (let c = this.firstChild; c; c = c.nextSibling) if (c.nodeType === ELEMENT) return c;
      return null;
    }
    get children() { return this.childNodes.filter((c) => c.nodeType === ELEMENT); }
    get body() { return this.querySelector("body") || this.documentElement; }
    get head() { return this.querySelector("head"); }
    get title() { const t = this.querySelector("title"); return t ? t.textContent : ""; }
    set title(v) { const t = this.querySelector("title"); if (t) t.textContent = v; }
    get readyState() { return ready; }
    get currentScript() { return wrap(H.current()); }
    // while the page loads: the HTML put after the script writing it
    // (each write after the last; whole elements only: a fragment is
    // parsed on its own); later it would replace the page: not done
    write(...a) {
      const at = this.currentScript;
      if (ready !== "loading" || !at || !at.parentNode) {
        console.warn("document.write after the page loaded: not done");
        return;
      }
      let end = written.get(at);
      if (end === undefined) {
        end = at.nextSibling;
        written.set(at, end);
      }
      const t = this.createElement("div");
      t.innerHTML = a.join("");
      while (t.firstChild) at.parentNode.insertBefore(t.firstChild, end);
    }
    writeln(...a) { this.write(...a, "\n"); }
    open() { return this; }
    close() {}
    get URL() { return location.href; }
    get documentURI() { return location.href; }
    get location() { return location; }
    set location(u) { location.href = u; }
    get domain() { return location.hostname; }
    get referrer() { return ""; }
    get cookie() { return ""; }
    set cookie(v) {}
    getElementById(id) { return wrap(H.byId(String(id))); }
    createElement(t) {
      const k = H.create(String(t));
      if (!k) throw new Error("createElement: not a name: " + t);
      return wrap(k);
    }
    createTextNode(s) { return wrap(H.createText(String(s))); }
    createDocumentFragment() { return this.createElement("div"); }
    createEvent() { return new Event(""); }
    querySelectorAll(s) { return Element.prototype.querySelectorAll.call(this, s); }
    querySelector(s) { return Element.prototype.querySelector.call(this, s); }
    getElementsByTagName(t) { return Element.prototype.getElementsByTagName.call(this, t); }
    getElementsByClassName(c) { return Element.prototype.getElementsByClassName.call(this, c); }
    getElementsByName(n) { return this.querySelectorAll('[name="' + String(n).replace(/"/g, '\\"') + '"]'); }
    get activeElement() { return this.body; }
    hasFocus() { return true; }
  }

  const document = wrap(H.doc());

  // --- the rest of the window ---

  const timers = new Map(); // cookie -> {fn, args, repeat, id}
  let tcookies = 0;
  function timer(fn, ms, args, repeat) {
    if (typeof fn === "string") { const code = fn; fn = () => (0, eval)(code); }
    if (typeof fn !== "function") return 0;
    const c = ++tcookies;
    const id = H.setTimer(Math.max(0, +ms || 0), repeat ? 1 : 0, c);
    if (id < 0) return 0;
    timers.set(c, { fn, args, repeat, id });
    return c;
  }
  globalThis.__timer = function (c) {
    const t = timers.get(c);
    if (!t) return;
    if (!t.repeat) timers.delete(c);
    t.fn(...t.args);
  };
  function clear(c) {
    const t = timers.get(c);
    if (t) { H.clearTimer(t.id); timers.delete(c); }
  }

  function store() {
    const IDX = "\u0000keys";
    const keys = () => JSON.parse(H.storeGet(IDX) || "[]");
    const s = {
      getItem(k) { return H.storeGet(String(k)); },
      setItem(k, v) {
        k = String(k);
        const ks = keys();
        if (!ks.includes(k)) { ks.push(k); H.storeSet(IDX, JSON.stringify(ks)); }
        H.storeSet(k, String(v));
      },
      removeItem(k) {
        k = String(k);
        H.storeSet(k, null);
        H.storeSet(IDX, JSON.stringify(keys().filter((x) => x !== k)));
      },
      clear() { for (const k of keys()) H.storeSet(k, null); H.storeSet(IDX, null); },
      key(i) { return keys()[i] ?? null; },
      get length() { return keys().length; },
    };
    return new Proxy(s, {
      get(t, p) { return typeof p !== "string" || p in t ? t[p] : t.getItem(p) ?? undefined; },
      set(t, p, v) { t.setItem(p, v); return true; },
      deleteProperty(t, p) { t.removeItem(p); return true; },
    });
  }

  // the document's state: its scripts run while it's "loading"
  let ready = "loading";
  // where each <script>'s document.write()s go: before what followed it
  const written = new Map();

  // where the page is: the host's address, a hash set by a script kept
  // here (a same-document move: hashchange; nothing scrolls)
  const URLRE = /^([a-z][a-z0-9+.-]*:)(?:\/\/(?:[^@\/?#]*@)?([^\/?#:]*)(?::(\d+))?)?([^?#]*)(\?[^#]*)?(#.*)?$/i;
  let hash = null;
  function parts() {
    const m = URLRE.exec(H.address()) || [];
    const protocol = (m[1] || "").toLowerCase(), hostname = (m[2] || "").toLowerCase();
    const port = m[3] || "", host = hostname + (port ? ":" + port : "");
    const pathname = m[4] || (hostname ? "/" : ""), search = m[5] && m[5] !== "?" ? m[5] : "";
    const h = hash !== null ? hash : m[6] && m[6] !== "#" ? m[6] : "";
    const origin = hostname ? protocol + "//" + host : "null";
    return { protocol, hostname, port, host, pathname, search, hash: h, origin,
      href: (hostname ? protocol + "//" + host : protocol) + pathname + search + h };
  }
  const location = {
    get href() { return parts().href; },
    set href(u) {
      u = String(u);
      if (u.startsWith("#")) this.hash = u;
      else H.go(u);
    },
    get protocol() { return parts().protocol; },
    get host() { return parts().host; },
    get hostname() { return parts().hostname; },
    get port() { return parts().port; },
    get pathname() { return parts().pathname; },
    get search() { return parts().search; },
    get origin() { return parts().origin; },
    get hash() { return parts().hash; },
    set hash(v) {
      v = String(v);
      v = v === "" || v === "#" ? "" : v.startsWith("#") ? v : "#" + v;
      const was = parts().href;
      if (v === parts().hash) return;
      hash = v;
      win.dispatchEvent(new HashChangeEvent("hashchange", { oldURL: was, newURL: parts().href }));
    },
    reload() {},
    assign(u) { this.href = u; },
    replace(u) { this.href = u; },
    toString() { return this.href; },
  };

  const say = (level) => (...a) => H.log(level, a.map((x) =>
    typeof x === "string" ? x : x instanceof Error ? String(x) : (() => { try { return JSON.stringify(x); } catch (e) { return String(x); } })()).join(" "));

  const CSS = { escape: (s) => String(s).replace(/[^a-zA-Z0-9_ -￿-]/g, (c) => "\\" + c) };
  const win = globalThis;
  const props = {
    window: win, self: win, globalThis: win, top: win, parent: win, frames: win,
    document, Event, CustomEvent, KeyboardEvent, MouseEvent, InputEvent, FocusEvent,
    HashChangeEvent,
    EventTarget, Node, Element, Text, Document,
    HTMLElement: Element, HTMLInputElement: Element, HTMLDivElement: Element,
    CSS,
    console: { log: say(0), info: say(0), debug: say(0), warn: say(1), error: say(2) },
    alert: (m) => H.alert(m === undefined ? "" : String(m)),
    confirm: (m) => H.confirm(m === undefined ? "" : String(m)),
    prompt: (m, d) => H.prompt(m === undefined ? "" : String(m), d === undefined ? "" : String(d)),
    setTimeout: (f, ms, ...a) => timer(f, ms, a, false),
    setInterval: (f, ms, ...a) => timer(f, ms, a, true),
    clearTimeout: clear,
    clearInterval: clear,
    requestAnimationFrame: (f) => timer(() => f(Date.now()), 16, [], false),
    cancelAnimationFrame: clear,
    queueMicrotask: (f) => Promise.resolve().then(f),
    localStorage: store(),
    sessionStorage: store(),
    // a page to go to is the browser's to open (a frame's script opening
    // a wiki page: SCP-245's)
    open: (u) => { if (u != null && String(u)) H.go(String(u)); return null; },
    location,
    navigator: { userAgent: "ctui-web", language: "en", onLine: true },
    getComputedStyle: (el) => el.style,
    matchMedia: () => ({ matches: false, addEventListener() {}, removeEventListener() {}, addListener() {} }),
    innerWidth: 640, innerHeight: 400, devicePixelRatio: 1,
    scrollTo() {}, scrollBy() {}, focus() {}, blur() {},
  };
  for (const [k, v] of Object.entries(props)) {
    Object.defineProperty(win, k, { value: v, writable: true, configurable: true, enumerable: true });
  }
  // the window's own listeners (load, DOMContentLoaded) live in the
  // script: the host's tree has no window
  for (const m of ["addEventListener", "removeEventListener", "dispatchEvent"]) {
    win[m] = EventTarget.prototype[m].bind(win);
  }
  for (const t of ONS) {
    Object.defineProperty(win, "on" + t,
      Object.getOwnPropertyDescriptor(EventTarget.prototype, "on" + t));
  }

  // the page's onclick="..." attributes, then DOMContentLoaded and load:
  // the host calls this once the frame's scripts have run
  globalThis.__loaded = function () {
    for (const t of ONS) {
      for (const el of document.querySelectorAll("[on" + t + "]")) {
        const code = el.getAttribute("on" + t);
        let fn;
        try {
          fn = new Function("event", code);
        } catch (e) {
          console.error("on" + t + ": " + e);
          continue;
        }
        // <body onload>: the window's
        if (t === "load" && el.localName === "body") win.onload = fn;
        else el["on" + t] = fn;
      }
    }
    ready = "interactive";
    document.dispatchEvent(new Event("DOMContentLoaded", { bubbles: true }));
    ready = "complete";
    win.dispatchEvent(new Event("load"));
  };
})();
