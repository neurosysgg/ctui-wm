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
  // the fragments made (a detached element whose children move when it's
  // put somewhere)
  const frags = new WeakSet();
  // the field whose text was last selected (select()): what
  // execCommand("copy") copies
  let selected = null;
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
  // what an object's listeners are kept by: a node's host number, else
  // a name of its own (the window, a request: each its own listeners)
  const others = new WeakMap();
  let nothers = 0;
  function earKey(o) {
    if (o && o.__k) return o.__k;
    let id = others.get(o);
    if (!id) others.set(o, id = "o" + ++nothers);
    return id;
  }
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
      this.eventPhase = 0;
      this.composed = !!init.composed;
    }
    preventDefault() { if (this.cancelable) this.defaultPrevented = true; }
    stopPropagation() { this.__stop = true; }
    stopImmediatePropagation() { this.__stop = true; this.__now = true; }
    composedPath() { return []; }
    get srcElement() { return this.target; }
    get cancelBubble() { return this.__stop; }
    set cancelBubble(v) { if (v) this.__stop = true; }
    get returnValue() { return !this.defaultPrevented; }
    set returnValue(v) { if (!v) this.preventDefault(); }
  }
  class CustomEvent extends Event {
    constructor(type, init) { super(type, init); this.detail = (init || {}).detail ?? null; }
  }
  // the old numbers keyCode / which still carry (the light pages' key
  // handlers switch on them: archlinux.org's suggestions)
  const KEYCODES = { Enter: 13, Escape: 27, Tab: 9, Backspace: 8, Delete: 46,
    ArrowLeft: 37, ArrowUp: 38, ArrowRight: 39, ArrowDown: 40, Home: 36, End: 35,
    PageUp: 33, PageDown: 34, " ": 32 };
  class KeyboardEvent extends Event {
    constructor(type, init) {
      super(type, init);
      init = init || {};
      this.key = init.key || "";
      const k = this.key;
      this.keyCode = this.which = init.keyCode ?? KEYCODES[k] ??
        (k.length === 1 ? k.toUpperCase().charCodeAt(0) : 0);
      this.charCode = type === "keypress" && k.length === 1 ? k.charCodeAt(0) : 0;
      this.code = init.code || (/^[a-z]$/i.test(k) ? "Key" + k.toUpperCase()
        : /^[0-9]$/.test(k) ? "Digit" + k : k === " " ? "Space" : k);
      this.altKey = !!init.altKey;
      this.ctrlKey = !!init.ctrlKey;
      this.shiftKey = !!init.shiftKey;
      this.metaKey = !!init.metaKey;
      this.repeat = false;
      this.isComposing = false;
    }
    getModifierState() { return false; }
  }
  class MouseEvent extends Event {
    constructor(type, init) {
      super(type, init);
      init = init || {};
      this.button = init.button | 0;
      this.buttons = init.buttons ?? (type === "mousedown" ? 1 << this.button : 0);
      this.clientX = this.pageX = this.screenX = this.x = this.offsetX = init.clientX || 0;
      this.clientY = this.pageY = this.screenY = this.y = this.offsetY = init.clientY || 0;
      this.altKey = !!init.altKey;
      this.ctrlKey = !!init.ctrlKey;
      this.shiftKey = !!init.shiftKey;
      this.metaKey = !!init.metaKey;
      this.detail = init.detail ?? (type === "click" ? 1 : 0);
      this.relatedTarget = init.relatedTarget || null;
    }
    getModifierState(k) { return !!{ Shift: this.shiftKey, Alt: this.altKey, Control: this.ctrlKey }[k]; }
  }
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
  class PopStateEvent extends Event {
    constructor(type, init) {
      super(type, init);
      this.state = init && init.state !== undefined ? init.state : null;
    }
  }

  // o's listeners for ev in its phase (capture: those added so), as the
  // event is at o; once ones taken out first
  function call(o, ev, capture) {
    const e = ears.get(earKey(o) + " " + ev.type);
    if (!e) return;
    for (const l of e.fns.filter((l) => l.capture === capture)) {
      if (l.once) e.fns = e.fns.filter((x) => x !== l);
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

  // the way from ev's target to the window, and the event told along it:
  // down through the capturing listeners, at the target, then up (if it
  // bubbles) -- a host's event and a script's own alike
  function propagate(ev) {
    const path = [];
    for (let o = ev.target; o; o = o === win ? null : o === document ? win : o.parentNode) {
      path.push(o);
    }
    if (path[path.length - 1] !== win && path[path.length - 1] === document) path.push(win);
    for (let i = path.length - 1; i > 0 && !ev.__stop; i--) {
      ev.eventPhase = 1;
      ev.currentTarget = path[i];
      call(path[i], ev, true);
    }
    for (const capture of [true, false]) {
      if (ev.__stop && capture) break;
      if (ev.__now) break;
      ev.eventPhase = 2;
      ev.currentTarget = path[0];
      call(path[0], ev, capture);
    }
    for (let i = 1; i < path.length && ev.bubbles && !ev.__stop; i++) {
      ev.eventPhase = 3;
      ev.currentTarget = path[i];
      call(path[i], ev, false);
    }
    ev.eventPhase = 0;
    ev.currentTarget = null;
    return !ev.defaultPrevented;
  }

  class EventTarget {
    addEventListener(type, fn, opts) {
      if (!fn) return;
      type = String(type);
      const capture = !!(opts === true || (opts && typeof opts === "object" && opts.capture));
      // the window hears what reaches the document (the host's tree has
      // no window)
      const k = this === win ? num(document) : num(this);
      const key = earKey(this) + " " + type;
      let e = ears.get(key);
      if (!e) {
        e = { k, type, fns: [], cookie: ++cookies };
        ears.set(key, e);
        byCookie.set(e.cookie, e);
        if (k) H.listen(k, type, e.cookie);
      }
      if (!e.fns.some((l) => l.fn === fn && l.capture === capture)) {
        e.fns.push({ fn, capture, once: !!(opts && typeof opts === "object" && opts.once) });
        const signal = opts && typeof opts === "object" ? opts.signal : null;
        if (signal && typeof signal.addEventListener === "function") {
          signal.addEventListener("abort", () => this.removeEventListener(type, fn, opts), { once: true });
        }
      }
    }
    removeEventListener(type, fn, opts) {
      const capture = !!(opts === true || (opts && typeof opts === "object" && opts.capture));
      const e = ears.get(earKey(this) + " " + String(type));
      if (!e) return;
      e.fns = e.fns.filter((l) => l.fn !== fn || l.capture !== capture);
    }
    // a script's own event (the host's default actions don't follow)
    dispatchEvent(ev) {
      ev.target = this;
      ev.__stop = ev.__now = false;
      return propagate(ev);
    }
  }

  // what doesn't go up the tree (the host's tree knows the same)
  const FLAT = new Set(["focus", "blur", "load", "unload", "scroll",
    "mouseenter", "mouseleave"]);
  const MOUSE = new Set(["click", "dblclick", "auxclick", "contextmenu", "mousedown",
    "mouseup", "mouseover", "mouseout", "mousemove", "mouseenter", "mouseleave"]);

  // the host heard an event a listener of ours is on: the first time for
  // this dispatch (serial), the whole way told here; the host's later
  // calls for it (the next nodes up) only hear how it went
  let told = { serial: -1, bits: 0 };
  globalThis.__hear = function (cookie, type, target, current, key, mods, button, x, y, serial) {
    if (!byCookie.get(cookie)) return 0;
    if (serial !== undefined && serial === told.serial) return told.bits;
    const bubbles = !FLAT.has(type);
    mods = mods | 0;
    const init = { bubbles, key: key || "", shiftKey: !!(mods & 1), altKey: !!(mods & 2),
      ctrlKey: !!(mods & 4), button: button | 0, clientX: x >= 0 ? x : 0, clientY: y >= 0 ? y : 0 };
    const ev = type === "keydown" || type === "keyup" || type === "keypress"
      ? new KeyboardEvent(type, init)
      : type === "focus" || type === "blur" || type === "focusin" || type === "focusout"
        ? new FocusEvent(type, init)
        : MOUSE.has(type) ? new MouseEvent(type, init)
          : type === "input" ? new InputEvent(type, init)
            : new Event(type, init);
    ev.isTrusted = true;
    ev.target = wrap(target);
    propagate(ev);
    const bits = (ev.defaultPrevented ? 1 : 0) | (ev.__stop ? 2 : 0);
    told = { serial, bits };
    return bits;
  };

  // --- observers (js-subset's host subset: a MutationObserver's records
  // are real, kept as the prelude's own writes happen; what intersects
  // is everything, at once; a size is the viewport's, told at the start
  // and on a resize) ---

  const watchers = []; // {mo, target, opts}
  const mpending = new Set();
  let mqueued = false;
  const watching = () => watchers.length > 0;
  function note(rec) {
    const r0 = { type: rec.type, target: rec.target, addedNodes: rec.addedNodes || [],
      removedNodes: rec.removedNodes || [], previousSibling: rec.previousSibling || null,
      nextSibling: rec.nextSibling || null, attributeName: rec.attributeName ?? null,
      attributeNamespace: null, oldValue: rec.oldValue ?? null };
    for (const w of watchers) {
      const o = w.opts, t = r0.type;
      if (w.target !== r0.target && !(o.subtree && w.target.contains(r0.target))) continue;
      if (t === "attributes" && (!o.attributes || (o.attributeFilter && !o.attributeFilter.includes(r0.attributeName)))) continue;
      if (t === "childList" && !o.childList) continue;
      if (t === "characterData" && !o.characterData) continue;
      const r = Object.assign({}, r0);
      if ((t === "attributes" && !o.attributeOldValue) || (t === "characterData" && !o.characterDataOldValue)) r.oldValue = null;
      w.mo.__records.push(r);
      mpending.add(w.mo);
    }
    if (mpending.size && !mqueued) {
      mqueued = true;
      Promise.resolve().then(() => {
        mqueued = false;
        const mos = [...mpending];
        mpending.clear();
        for (const mo of mos) {
          const recs = mo.takeRecords();
          if (!recs.length) continue;
          try { mo.__fn.call(mo, recs, mo); } catch (e) { console.error(e && e.stack ? e + "\n" + e.stack : String(e)); }
        }
      });
    }
  }
  class MutationObserver {
    constructor(fn) {
      if (typeof fn !== "function") throw new TypeError("MutationObserver: a function wanted");
      this.__fn = fn;
      this.__records = [];
    }
    observe(target, opts) {
      opts = Object.assign({}, opts || {});
      if (opts.attributeOldValue || opts.attributeFilter) opts.attributes = opts.attributes ?? true;
      if (opts.characterDataOldValue) opts.characterData = opts.characterData ?? true;
      if (!opts.childList && !opts.attributes && !opts.characterData) {
        throw new TypeError("MutationObserver: childList, attributes or characterData wanted");
      }
      const i = watchers.findIndex((w) => w.mo === this && w.target === target);
      if (i >= 0) watchers[i].opts = opts;
      else watchers.push({ mo: this, target, opts });
    }
    disconnect() {
      for (let i = watchers.length - 1; i >= 0; i--) if (watchers[i].mo === this) watchers.splice(i, 1);
      this.__records = [];
    }
    takeRecords() { const r = this.__records; this.__records = []; return r; }
  }

  // a rect: x, y, width, height and its sides
  const rect = (x, y, w, h) => ({ x, y, width: w, height: h, top: y, left: x, right: x + w, bottom: y + h,
    toJSON() { return { x, y, width: w, height: h }; } });
  class IntersectionObserver {
    constructor(fn, opts) {
      this.__fn = fn;
      this.__seen = new Set();
      this.root = (opts && opts.root) || null;
      this.rootMargin = (opts && opts.rootMargin) || "0px";
      this.thresholds = [].concat((opts && opts.threshold) ?? 0);
    }
    observe(el) {
      if (this.__seen.has(el)) return;
      this.__seen.add(el);
      // seen at once, whole: lazy pictures and "load more" come now, as a
      // text browser wants them
      timer(() => {
        if (!this.__seen.has(el)) return;
        const [w, h] = H.viewport();
        const r = el.getBoundingClientRect();
        this.__fn([{ target: el, isIntersecting: true, intersectionRatio: 1, time: Date.now(),
          boundingClientRect: r, intersectionRect: r, rootBounds: rect(0, 0, w, h) }], this);
      }, 0, [], false);
    }
    unobserve(el) { this.__seen.delete(el); }
    disconnect() { this.__seen.clear(); }
    takeRecords() { return []; }
  }
  const sizers = new Set(); // the ResizeObservers watching
  class ResizeObserver {
    constructor(fn) { this.__fn = fn; this.__els = new Set(); }
    observe(el) {
      this.__els.add(el);
      sizers.add(this);
      timer(() => this.__tell([el]), 0, [], false);
    }
    unobserve(el) { this.__els.delete(el); }
    disconnect() { this.__els.clear(); sizers.delete(this); }
    __tell(els) {
      const [w] = H.viewport();
      const es = els.filter((el) => this.__els.has(el)).map((el) => ({ target: el,
        contentRect: rect(0, 0, w, 16), borderBoxSize: [{ inlineSize: w, blockSize: 16 }],
        contentBoxSize: [{ inlineSize: w, blockSize: 16 }],
        devicePixelContentBoxSize: [{ inlineSize: w, blockSize: 16 }] }));
      if (es.length) this.__fn(es, this);
    }
  }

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
    set textContent(v) {
      if (!watching()) { H.setText(this.__k, v == null ? "" : String(v)); return; }
      if (this.nodeType === TEXT) {
        const old = this.textContent;
        H.setText(this.__k, v == null ? "" : String(v));
        note({ type: "characterData", target: this, oldValue: old });
        return;
      }
      const gone = this.childNodes;
      H.setText(this.__k, v == null ? "" : String(v));
      note({ type: "childList", target: this, removedNodes: gone, addedNodes: this.childNodes });
    }
    get nodeValue() { return this.nodeType === TEXT ? this.textContent : null; }
    set nodeValue(v) { if (this.nodeType === TEXT) this.textContent = v; }
    appendChild(c) {
      if (frags.has(c)) {
        // a fragment: its children go, it stays empty
        while (c.firstChild) this.appendChild(c.firstChild);
        return c;
      }
      const prev = watching() ? this.lastChild : null;
      if (!H.insert(num(c), this.__k, 0)) throw new Error("appendChild: can't put it there");
      if (watching()) note({ type: "childList", target: this, addedNodes: [c], previousSibling: prev });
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
      if (frags.has(c)) {
        while (c.firstChild) this.insertBefore(c.firstChild, ref);
        return c;
      }
      if (!H.insert(num(c), this.__k, num(ref))) throw new Error("insertBefore: can't put it there");
      if (watching()) note({ type: "childList", target: this, addedNodes: [c], previousSibling: c.previousSibling, nextSibling: ref || null });
      return c;
    }
    removeChild(c) {
      if (!c || c.parentNode !== this) throw new Error("removeChild: not a child");
      const prev = c.previousSibling, next = c.nextSibling;
      H.remove(num(c));
      if (watching()) note({ type: "childList", target: this, removedNodes: [c], previousSibling: prev, nextSibling: next });
      return c;
    }
    replaceChild(n, old) {
      this.insertBefore(n, old);
      return this.removeChild(old);
    }
    remove(i) {
      if (i !== undefined && this.localName === "select") {
        const o = this.options[i];
        if (o) o.remove();
        return;
      }
      if (this.parentNode) this.parentNode.removeChild(this);
    }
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
    setAttribute(n, v) {
      n = String(n).toLowerCase();
      const old = watching() ? this.getAttribute(n) : null;
      H.setAttr(this.__k, n, String(v));
      if (watching()) note({ type: "attributes", target: this, attributeName: n, oldValue: old });
    }
    removeAttribute(n) {
      n = String(n).toLowerCase();
      const old = watching() ? this.getAttribute(n) : null;
      H.setAttr(this.__k, n, null);
      if (watching() && old !== null) note({ type: "attributes", target: this, attributeName: n, oldValue: old });
    }
    get isContentEditable() {
      for (let o = this; o && o.nodeType === ELEMENT; o = o.parentNode) {
        const v = o.getAttribute("contenteditable");
        if (v !== null) return v !== "false";
      }
      return false;
    }
    get contentEditable() { return this.getAttribute("contenteditable") ?? "inherit"; }
    // what a field's text selected is, for execCommand("copy")
    select() { selected = this; }
    setSelectionRange() { selected = this; }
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
    set innerHTML(v) {
      const gone = watching() ? this.childNodes : null;
      H.setHtml(this.__k, v == null ? "" : String(v));
      if (gone) note({ type: "childList", target: this, removedNodes: gone, addedNodes: this.childNodes });
    }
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
    // <select> and <option> (Python docs' version pickers build theirs)
    get options() {
      const os = this.localName === "select" || this.localName === "datalist"
        ? this.querySelectorAll("option") : [];
      Object.defineProperty(os, "selectedIndex", {
        get: () => this.selectedIndex, set: (i) => { this.selectedIndex = i; } });
      os.item = (i) => os[i] ?? null;
      os.add = (o, before) => this.add(o, before);
      return os;
    }
    get length() { return this.localName === "select" ? this.options.length : undefined; }
    get selectedIndex() {
      if (this.localName !== "select") return undefined;
      const os = this.querySelectorAll("option");
      const i = os.findIndex((o) => o.hasAttribute("selected"));
      return i >= 0 ? i : os.length && !this.hasAttribute("multiple") ? 0 : -1;
    }
    set selectedIndex(i) {
      if (this.localName !== "select") return;
      this.querySelectorAll("option").forEach((o, k) => o.toggleAttribute("selected", k === +i));
    }
    get selectedOptions() { return this.options.filter((o) => o.selected); }
    add(o, before) {
      if (this.localName !== "select") return;
      const ref = typeof before === "number" ? this.options[before] : before;
      ref && ref.parentNode ? ref.parentNode.insertBefore(o, ref) : this.appendChild(o);
    }
    get text() {
      return this.localName === "option" || this.localName === "a" ? this.textContent.replace(/\s+/g, " ").trim()
        : undefined;
    }
    set text(v) { if (this.localName === "option" || this.localName === "a") this.textContent = v; }
    get label() { return this.localName === "option" ? this.getAttribute("label") ?? this.text : undefined; }
    get index() {
      const s = this.localName === "option" ? this.closest("select") : null;
      return s ? s.options.indexOf(this) : 0;
    }
    get defaultSelected() { return this.hasAttribute("selected"); }
    focus() {}
    blur() {}
    click() { this.dispatchEvent(new MouseEvent("click", { bubbles: true })); }
    // a form sent as the user's would be: a GET's page gone to, a POST
    // the host's to send (asked about as the user's own; its own site's
    // only), in the form's enctype
    submit() {
      if (this.localName !== "form") return;
      const method = (this.getAttribute("method") || "get").toLowerCase();
      const action = this.getAttribute("action");
      const u = new web.URL(action === null || action === "" ? location.href : action, baseURI());
      const fd = new web.FormData(this);
      u.hash = "";
      if (method !== "post") {
        u.search = new web.URLSearchParams(fd).toString();
        H.go(u.href);
        return;
      }
      const enc = (this.getAttribute("enctype") || "").toLowerCase();
      if (enc === "multipart/form-data") {
        const [text, boundary] = web.FormData.__multipart(fd);
        H.post(u.href, "multipart/form-data; boundary=" + boundary, text);
      } else if (enc === "text/plain") {
        H.post(u.href, "text/plain", [...fd].map(([k, v]) => k + "=" + v + "\r\n").join(""));
      } else {
        H.post(u.href, "application/x-www-form-urlencoded", new web.URLSearchParams(fd).toString());
      }
    }
    requestSubmit() {
      if (this.dispatchEvent(new Event("submit", { bubbles: true, cancelable: true }))) this.submit();
    }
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
    getClientRects() { return [this.getBoundingClientRect()]; }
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
  // what the page's addresses resolve against: its <base>, else itself
  function baseURI() {
    const b = document.querySelector("base[href]");
    try {
      return b ? new web.URL(b.getAttribute("href"), H.address()).href : H.address();
    } catch (e) {
      return H.address();
    }
  }
  // an href / src read as the address it names (as written if it isn't one)
  for (const u of URLS) {
    Object.defineProperty(Element.prototype, u, {
      get() {
        const v = this.getAttribute(u);
        if (v === null) return "";
        try { return new web.URL(v, baseURI()).href; } catch (e) { return v; }
      },
      set(v) { this.setAttribute(u, v); },
    });
  }
  // onclick = fn, and the page's own onclick="..." attributes
  const ONS = ["click", "dblclick", "input", "change", "submit", "keydown", "keyup", "keypress",
    "focus", "blur", "load", "hashchange", "popstate", "mouseover", "mouseout", "mousedown", "mouseup"];
  // configurable as a browser's: a page's own global function onclick
  // (HN's) takes the window's place instead of failing its whole script
  for (const t of ONS) {
    Object.defineProperty(EventTarget.prototype, "on" + t, {
      configurable: true,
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
          const e = ears.get(earKey(this) + " " + t);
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
    get baseURI() { return baseURI(); }
    get location() { return location; }
    set location(u) { location.href = u; }
    get domain() { return location.hostname; }
    get referrer() { return ""; }
    get cookie() { return H.cookieGet(); }
    set cookie(v) { H.cookieSet(String(v)); }
    getElementById(id) { return wrap(H.byId(String(id))); }
    createElement(t) {
      const k = H.create(String(t));
      if (!k) throw new Error("createElement: not a name: " + t);
      return wrap(k);
    }
    createTextNode(s) { return wrap(H.createText(String(s))); }
    createDocumentFragment() {
      const f = this.createElement("div");
      frags.add(f);
      return f;
    }
    createEvent() { return new Event(""); }
    querySelectorAll(s) { return Element.prototype.querySelectorAll.call(this, s); }
    querySelector(s) { return Element.prototype.querySelector.call(this, s); }
    getElementsByTagName(t) { return Element.prototype.getElementsByTagName.call(this, t); }
    getElementsByClassName(c) { return Element.prototype.getElementsByClassName.call(this, c); }
    getElementsByName(n) { return this.querySelectorAll('[name="' + String(n).replace(/"/g, '\\"') + '"]'); }
    get activeElement() { return this.body; }
    // only "copy" (of the field whose text was selected), while the user
    // acts; the rest aren't offered
    execCommand(cmd) {
      if (String(cmd).toLowerCase() !== "copy") return false;
      const t = selected ? String(selected.value ?? selected.textContent ?? "") : "";
      return t !== "" && H.copy(t) === 0;
    }
    queryCommandSupported(cmd) { return String(cmd).toLowerCase() === "copy"; }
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
    set search(v) { const u = new web.URL(parts().href); u.search = v; H.go(u.href); },
    set pathname(v) { const u = new web.URL(parts().href); u.pathname = v; H.go(u.href); },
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
    reload() { H.go(parts().href); },
    assign(u) { this.href = u; },
    replace(u) { this.href = u; },
    toString() { return this.href; },
  };

  // the session's history as the page's scripts keep it: the entries
  // they pushed (an address each: the host's while shown, set_address),
  // their states. The browser's Back goes through them first (the host
  // calls __historyBack() while H.history() said there are some), each
  // step a popstate; history.back() / forward() / go() move through them
  // here, past them nothing
  const entries = [{ url: null, state: null }];
  let at = 0;
  function clone(state) {
    return state === undefined ? null : JSON.parse(JSON.stringify(state) ?? "null");
  }
  function address(url) {
    if (url !== undefined && url !== null) {
      if (H.setAddress(String(url)) !== 0) {
        throw new web.DOMException("history: not this page's origin", "SecurityError");
      }
      hash = null;
    }
    return parts().href;
  }
  // the entry i shown: its address, its state, popstate (hashchange too
  // when only the fragment differs)
  function step(i) {
    if (i < 0 || i >= entries.length || i === at) return;
    const was = parts().href, e = entries[i];
    at = i;
    if (e.url !== null) {
      H.setAddress(e.url);
      hash = null;
    }
    H.history(at);
    win.dispatchEvent(new PopStateEvent("popstate", { state: e.state }));
    const now = parts().href;
    if (was !== now && was.split("#")[0] === now.split("#")[0]) {
      win.dispatchEvent(new HashChangeEvent("hashchange", { oldURL: was, newURL: now }));
    }
  }
  globalThis.__historyBack = () => step(at - 1);
  const history = {
    get length() { return entries.length; },
    get state() { return entries[at].state; },
    scrollRestoration: "auto",
    pushState(state, title, url) {
      if (entries[at].url === null) entries[at].url = parts().href;
      const e = { state: clone(state), url: address(url) };
      entries.splice(at + 1, entries.length, e);
      at++;
      H.history(at);
    },
    replaceState(state, title, url) {
      entries[at] = { state: clone(state), url: address(url) };
    },
    // a browser's are queued, not done at once
    back() { setTimeout(() => step(at - 1), 0); },
    forward() { setTimeout(() => step(at + 1), 0); },
    go(n) { n = Math.trunc(+n || 0); if (n) setTimeout(() => step(at + n), 0); },
  };

  // matchMedia: the page's @media evaluator, asked again on a resize
  const queries = new Set(); // the MediaQueryLists listened to
  function matchMedia(q) {
    q = String(q);
    const mql = new EventTarget();
    let was = H.media(q);
    Object.defineProperties(mql, {
      media: { value: q, enumerable: true },
      matches: { get: () => H.media(q), enumerable: true },
      __was: { get: () => was, set: (v) => { was = v; } },
    });
    mql.addListener = (fn) => mql.addEventListener("change", fn);
    mql.removeListener = (fn) => mql.removeEventListener("change", fn);
    let on = null;
    Object.defineProperty(mql, "onchange", { get: () => on, set: (fn) => {
      if (on) mql.removeEventListener("change", on);
      on = typeof fn === "function" ? fn : null;
      if (on) mql.addEventListener("change", on);
    } });
    queries.add(mql);
    return mql;
  }
  // the terminal resized (the host's): resize, the queries whose answer
  // changed, the ResizeObservers
  globalThis.__resized = function () {
    win.dispatchEvent(new Event("resize"));
    for (const mql of queries) {
      const now = H.media(mql.media);
      if (now !== mql.__was) {
        mql.__was = now;
        const ev = new Event("change");
        ev.matches = now;
        ev.media = mql.media;
        mql.dispatchEvent(ev);
      }
    }
    for (const r of sizers) r.__tell([...r.__els]);
  };

  // getComputedStyle: what the cascade computed (what the terminal
  // honours), the element's own style attribute for the rest
  function computedStyle(el) {
    const m = new Map();
    for (const d of (el && el.__k ? H.computed(el.__k) || "" : "").split(";")) {
      const i = d.indexOf(":");
      if (i > 0) m.set(d.slice(0, i).trim(), d.slice(i + 1).trim());
    }
    const own = el && el.style ? el.style : null;
    const get = (p) => {
      p = String(p).toLowerCase();
      return m.has(p) ? m.get(p) : own ? own.getPropertyValue(p) : "";
    };
    return new Proxy({ getPropertyValue: get, get length() { return m.size; },
      item: (i) => [...m.keys()][i] ?? "", get cssText() { return [...m].map(([k, v]) => k + ": " + v).join("; "); } }, {
      get(t, p) { return typeof p !== "string" || p in t ? t[p] : get(kebab(p)); },
      set() { return true; },
    });
  }

  const say = (level) => (...a) => H.log(level, a.map((x) =>
    typeof x === "string" ? x : x instanceof Error ? String(x) : (() => { try { return JSON.stringify(x); } catch (e) { return String(x); } })()).join(" "));

  // the HTML...Element names: a check of an element's tag (instanceof
  // HTMLLinkElement: a <link>), each an Element otherwise
  function tagClasses() {
    const TAGS = { Anchor: "a", Area: "area", Audio: "audio", Base: "base", Body: "body",
      BR: "br", Button: "button", Canvas: "canvas", DList: "dl", Details: "details",
      Dialog: "dialog", Div: "div", Form: "form", Heading: "h1,h2,h3,h4,h5,h6",
      Head: "head", HR: "hr", Html: "html", IFrame: "iframe", Image: "img",
      Input: "input", Label: "label", LI: "li", Link: "link", Meta: "meta",
      OList: "ol", Option: "option", Paragraph: "p", Pre: "pre", Script: "script",
      Select: "select", Span: "span", Style: "style", Table: "table",
      TableCell: "td,th", TableRow: "tr", Template: "template", TextArea: "textarea",
      Title: "title", UList: "ul", Video: "video" };
    const out = {};
    for (const [name, tags] of Object.entries(TAGS)) {
      const set = tags.split(",");
      const C = class extends Element {};
      Object.defineProperty(C, "name", { value: "HTML" + name + "Element" });
      Object.defineProperty(C, Symbol.hasInstance, {
        value: (o) => o instanceof Element && set.includes(o.localName) });
      out["HTML" + name + "Element"] = C;
    }
    out.HTMLUnknownElement = Element;
    return out;
  }

  // the network and addresses (web.js)
  const web = globalThis.__web(H, EventTarget, Event);
  delete globalThis.__web;

  const CSS = { escape: (s) => String(s).replace(/[^a-zA-Z0-9_ -￿-]/g, (c) => "\\" + c) };
  const win = globalThis;
  const props = {
    window: win, self: win, globalThis: win, top: win, parent: win, frames: win,
    document, Event, CustomEvent, KeyboardEvent, MouseEvent, InputEvent, FocusEvent,
    HashChangeEvent, PopStateEvent,
    ...web,
    EventTarget, Node, Element, Text, Document,
    HTMLElement: Element, ...tagClasses(),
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
    history,
    // custom elements are kept, never made (no shadow DOM: the element
    // stays as the page wrote it, as without scripts)
    customElements: (() => {
      const defs = new Map();
      return {
        define(name, C) { defs.set(String(name), C); },
        get(name) { return defs.get(String(name)); },
        getName(C) { for (const [n, c] of defs) if (c === C) return n; return null; },
        whenDefined(name) { return defs.has(String(name)) ? Promise.resolve(defs.get(String(name))) : new Promise(() => {}); },
        upgrade() {},
      };
    })(),
    navigator: {
      userAgent: "ctui-web", language: "en", languages: ["en"], onLine: true,
      cookieEnabled: true,
      // onto the user's clipboard, only while their click or key is heard
      clipboard: {
        writeText: (t) => H.copy(String(t)) === 0 ? Promise.resolve()
          : Promise.reject(new web.DOMException("not while the user acts", "NotAllowedError")),
        readText: () => Promise.reject(new web.DOMException("not readable", "NotAllowedError")),
      },
      // analytics' last word as a page goes: dropped
      sendBeacon: () => true,
    },
    getComputedStyle: computedStyle,
    matchMedia,
    MutationObserver, IntersectionObserver, ResizeObserver,
    devicePixelRatio: 1,
    scrollTo() {}, scrollBy() {}, focus() {}, blur() {},
  };
  for (const [k, v] of Object.entries(props)) {
    Object.defineProperty(win, k, { value: v, writable: true, configurable: true, enumerable: true });
  }
  // the viewport, as @media sees it
  for (const [k, i] of [["innerWidth", 0], ["innerHeight", 1], ["outerWidth", 0], ["outerHeight", 1]]) {
    Object.defineProperty(win, k, { get: () => H.viewport()[i], configurable: true, enumerable: true });
  }
  const screen = { get width() { return H.viewport()[0]; }, get height() { return H.viewport()[1]; },
    get availWidth() { return H.viewport()[0]; }, get availHeight() { return H.viewport()[1]; },
    colorDepth: 24, pixelDepth: 24 };
  Object.defineProperty(win, "screen", { value: screen, writable: true, configurable: true });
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
