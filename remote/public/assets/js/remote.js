// ctui-remote: the page follows the desktop.
//
// Everything is drawn by the server; this only fetches the page again and swaps in the parts
// that changed. A page asks to be fetched again by its <main data-poll="MS">; the request says
// X-Requested-With, so the answer is phpanta's fragment (<title> and <main>), not a whole document.
// A press is the form's own POST, sent from here: ctui-remote answers it with a 303 back to the
// page, which fetch follows, so the press's answer is already the page after it. Links in the
// header go the same way, with the address put in the history.
//
// Without this script every button still works as a form and the page reloads after it.

const FRAGMENT = { 'X-Requested-With': 'XMLHttpRequest' };

// a press's effect can land a moment after its answer (a player's reply, a window closing)
const AFTER_PRESS_MS = 300;

let timer = 0;
let polling = null; // the poll in flight, an AbortController
let pressing = 0; // presses in flight: no poll meanwhile

// the parts of <main> that are swapped one by one: a card by its id, the rest by what it is
function key(node) {
  return node.id || `${node.tagName}.${node.className}`;
}

// puts the fetched page in place, keeping every part that is unchanged; false if it isn't one
function apply(doc) {
  const next = doc.querySelector('main');
  const main = document.querySelector('main');

  if (!next || !main) {
    return false;
  }

  const title = doc.querySelector('title');

  if (title && document.title !== title.textContent) {
    document.title = title.textContent;
  }

  if (next.dataset.poll !== main.dataset.poll) {
    next.dataset.poll === undefined ? delete main.dataset.poll : (main.dataset.poll = next.dataset.poll);
  }

  if (main.innerHTML === next.innerHTML) {
    return true;
  }

  const kept = new Map([...main.children].map((node) => [key(node), node]));
  const parts = [...next.children].map((node) => {
    const old = kept.get(key(node));

    return old && old.outerHTML === node.outerHTML ? old : document.adoptNode(node);
  });

  // only the parts that are new or moved are touched: an unchanged card keeps its node
  parts.forEach((part, i) => {
    if (main.children[i] !== part) {
      main.insertBefore(part, main.children[i] ?? null);
    }
  });

  while (main.children.length > parts.length) {
    main.lastElementChild.remove();
  }

  return true;
}

async function fetchPage(url, init = {}) {
  const res = await fetch(url, {
    ...init,
    headers: { ...FRAGMENT, ...(init.headers ?? {}) },
    credentials: 'same-origin',
    cache: 'no-store',
  });
  const doc = new DOMParser().parseFromString(await res.text(), 'text/html');

  return { res, doc };
}

function online(yes) {
  document.body.classList.toggle('offline', !yes);
}

// shows an answer: the page it is (moving to its address if that changed), or else -- a refusal
// in plain text, a 403 for a form whose token expired -- the page loaded afresh, which gets a
// fresh token
function show(res, doc) {
  online(true);

  if (!apply(doc)) {
    location.reload();
    return;
  }

  const there = new URL(res.url, location.href);

  if (there.pathname !== location.pathname) {
    history.pushState(null, '', there.pathname);
  }
}

function schedule(ms) {
  clearTimeout(timer);

  const every = Number(document.querySelector('main')?.dataset.poll);

  if (document.visibilityState === 'visible' && (ms !== undefined || every > 0)) {
    timer = setTimeout(poll, ms ?? every);
  }
}

async function poll() {
  clearTimeout(timer);

  if (pressing > 0) {
    return; // the press schedules the next one
  }

  polling?.abort();
  polling = new AbortController();

  try {
    const { res, doc } = await fetchPage(location.pathname, { signal: polling.signal });
    show(res, doc);
  } catch (fault) {
    if (fault.name === 'AbortError') {
      return;
    }

    online(false);
  }

  schedule();
}

async function press(form, button) {
  const data = new URLSearchParams(new FormData(form));

  if (button?.name) {
    data.append(button.name, button.value);
  }

  pressing++;
  polling?.abort();
  clearTimeout(timer);
  button?.classList.add('busy');

  try {
    const { res, doc } = await fetchPage(form.action, { method: 'POST', body: data });
    show(res, doc);
  } catch {
    online(false);
  } finally {
    button?.classList.remove('busy');
    pressing--;
    schedule(AFTER_PRESS_MS);
  }
}

async function go(url, push) {
  polling?.abort();
  clearTimeout(timer);

  try {
    const { res, doc } = await fetchPage(url);

    if (!apply(doc)) {
      location.assign(url);
      return;
    }

    online(true);

    if (push) {
      history.pushState(null, '', new URL(res.url, location.href).pathname);
    }

    scrollTo(0, 0);
  } catch {
    location.assign(url);
    return;
  }

  schedule();
}

document.addEventListener('submit', (event) => {
  const form = event.target;

  if (form instanceof HTMLFormElement && form.method === 'post') {
    event.preventDefault();
    press(form, event.submitter);
  }
});

document.addEventListener('click', (event) => {
  const link = event.target instanceof Element ? event.target.closest('a[href^="/"]') : null;

  if (!link || event.defaultPrevented || event.button !== 0 || event.metaKey || event.ctrlKey || event.shiftKey) {
    return;
  }

  event.preventDefault();

  const url = new URL(link.href);

  url.pathname === location.pathname ? poll() : go(url.pathname, true);
});

addEventListener('popstate', () => go(location.pathname, false));

// a phone puts the page away: no polling meanwhile, and the state at once when it is back
document.addEventListener('visibilitychange', () => {
  if (document.visibilityState === 'visible') {
    poll();
  } else {
    clearTimeout(timer);
    polling?.abort();
  }
});

// Safari restores a page from its back/forward cache without running anything again
addEventListener('pageshow', (event) => {
  if (event.persisted) {
    poll();
  }
});

schedule();
