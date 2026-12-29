// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_scripts.h"

namespace clu {

// The page's links, buttons and fields, each with a ref the act script finds again: the top document, its open shadow
// roots and its same-origin frames, in page order. Values of fields are never read, except a button's label, and neither
// is editable content: no text of a contenteditable element, of anything inside one or around one, of a custom text box
// (role=textbox and the like) or of a designMode document. A ref stays an element's own for as long as its document
// lives (__rioAgentIds), so what an action changed can be told apart; refs live in the isolated world's global, so a new
// document forgets them. Each ref carries the facts the pause check needs (factsOf): its name, does it submit, does its
// form hold password or card fields, where it posts, and for a field whose Enter submits the form, that form's default
// button's label. Enter submits from a text field and from a <select> (Mac's menu list and every list box call
// SubmitImplicitly). The default button is found as Chromium's HTMLFormElement::SubmitImplicitly finds it: the first
// submit control in tree order among the form's listed elements, image buttons and controls tied by form= included
// (form.elements leaves image buttons out), never a menu-list <select>'s own button (HTMLButtonElement::OwnerSelect).
// From a field that is the first one even when disabled (then nothing submits); from a <select> it is the first enabled
// one. `gen` is a random token from the browser, unique to this snapshot in every document, so an action checked against
// one snapshot never acts on another's refs, in this document or one back from the back/forward cache. `opts.root` keeps
// `shown` to the refs inside one ref, `opts.visible` to those on screen and `opts.urls` adds each link's address; every
// ref is reported and checked whatever they say. The other scripts use what it leaves in window.__rioAgentLib.
// scripts/chromium/agent-snapshot.test.ts runs this script in jsdom.
const char16_t kSnapshotScript[] = uR"JS(((gen, opts) => {
  opts = opts || {};
  const editable = '[contenteditable]:not([contenteditable="false" i])';
  const textRoles = '[role=textbox],[role=searchbox],[role=combobox],[role=spinbutton]';
  const sel = 'a[href],button,input,select,textarea,summary,[role=button],[role=link],[role=checkbox],[role=tab],' +
    '[role=menuitem],[role=menuitemcheckbox],[role=menuitemradio],[role=option],[role=radio],[role=switch],' +
    '[role=slider],[role=treeitem],[draggable=true],' + textRoles + ',' + editable;
  const editing = (el) => el.ownerDocument.designMode === 'on' || el.isContentEditable === true || !!el.closest(editable);
  const typed = (el) => editing(el) || el.matches(textRoles) || !!el.querySelector(editable + ',' + textRoles);
  const text = (el) => (['INPUT', 'TEXTAREA', 'SELECT'].includes(el.tagName) || typed(el) ? '' : el.innerText) || '';
  // The words of a field's <label>, without the text of a field inside it.
  const labelOf = (el) => {
    const label = el.labels && el.labels[0];
    if (!label || typed(label)) return '';
    const take = (node) => Array.from(node.childNodes).map((n) => n.nodeType === 3 ? n.data :
      n.nodeType === 1 && !n.matches('input,textarea,select,button,script,style') ? take(n) : '').join(' ');
    return take(label);
  };
  // The frame's document when this page may read it: same origin, else null.
  const frameDoc = (f) => { try { return f.contentDocument; } catch (e) { return null; } };
  const isFrame = (el) => el.tagName === 'IFRAME' || el.tagName === 'FRAME';
  // Every element of the page in order, shadow roots and same-origin frames inside their owners. False when it stopped
  // early.
  const each = (visit) => {
    const end = performance.now() + 2000;
    let seen = 0;
    const walk = (root, depth) => {
      if (depth > 40) return true;
      for (const el of root.querySelectorAll('*')) {
        if (++seen > 150000 || ((seen & 1023) === 0 && performance.now() > end)) return false;
        if (visit(el) === false) return false;
        if (el.shadowRoot && !walk(el.shadowRoot, depth + 1)) return false;
        if (isFrame(el)) {
          const doc = frameDoc(el);
          if (doc && !walk(doc, depth + 1)) return false;
        }
      }
      return true;
    };
    return walk(document, 0);
  };
  const parentOf = (n) => n.parentElement || (n.getRootNode() && n.getRootNode().host) || null;
  // closest() that climbs out of shadow roots.
  const closest = (n, what) => {
    while (n) {
      const found = n.closest ? n.closest(what) : null;
      if (found) return found;
      n = (n.getRootNode && n.getRootNode().host) || null;
    }
    return null;
  };
  const selectButton = (el) => !!el.parentElement && el.parentElement.tagName === 'SELECT' &&
    !el.parentElement.multiple && el.parentElement.size <= 1 && el.parentElement.firstElementChild === el;
  const isSubmit = (el) => (el.tagName === 'BUTTON' && (el.type || 'submit') === 'submit' && !selectButton(el)) ||
    (el.tagName === 'INPUT' && ['submit', 'image'].includes(el.type));
  // [name, submit, form has a password field, form has card fields, action, Enter submits, default button's label]
  const factsOf = (el, defaults) => {
    const defaultOf = (form, enabled) => {
      if (!defaults.has(form)) {
        const submits = Array.from(form.getRootNode().querySelectorAll('button,input'))
          .filter((e) => e.form === form && isSubmit(e));
        defaults.set(form, [submits[0] || null, submits.find((e) => !e.matches(':disabled')) || null]);
      }
      return defaults.get(form)[enabled ? 1 : 0];
    };
    const tag = el.tagName.toLowerCase();
    const label = tag === 'input' && el.type === 'image' ? el.alt :
      tag === 'input' && ['submit', 'button', 'reset'].includes(el.type) ? el.value : '';
    const name = (el.getAttribute('aria-label') || text(el) || label || labelOf(el) ||
      el.placeholder || el.title || el.name || '').replace(/\s+/g, ' ').trim().slice(0, 80);
    const form = el.form || closest(el, 'form');
    const submit = isSubmit(el) && (tag === 'input' || !!form);
    // Enter in a form's input or select submits it as its default button would (HTML's implicit submission).
    const implicit = !!el.form && (tag === 'select' ||
      (tag === 'input' && !['submit', 'image', 'button', 'reset', 'file'].includes(el.type)));
    const def = submit ? el : implicit ? defaultOf(el.form, tag === 'select') : null;
    const defLabel = implicit && def ? (def.getAttribute('aria-label') ||
      (def.tagName === 'INPUT' ? (def.type === 'image' ? def.alt : def.value) : text(def)) || def.title || '')
      .replace(/\s+/g, ' ').trim().slice(0, 200) : '';
    return [
      name,
      submit,
      !!form && !!form.querySelector('input[type=password]'),
      !!form && !!form.querySelector('input[autocomplete^="cc-"],input[name*=cardnumber i],input[name*=card_number i]'),
      form ? String((def && def.getAttribute('formaction')) || form.getAttribute('action') || '').slice(0, 500) : '',
      implicit,
      defLabel
    ];
  };
  // How far a document's (0, 0) is from the window's: the sum of its frames' content boxes.
  const offsetOf = (doc) => {
    let x = 0, y = 0;
    for (let f = doc.defaultView && doc !== document && doc.defaultView.frameElement; f;
         f = f.ownerDocument !== document && f.ownerDocument.defaultView.frameElement) {
      const r = f.getBoundingClientRect(), s = f.ownerDocument.defaultView.getComputedStyle(f);
      x += r.left + (f.clientLeft || 0) + (parseFloat(s.paddingLeft) || 0);
      y += r.top + (f.clientTop || 0) + (parseFloat(s.paddingTop) || 0);
    }
    return { x, y };
  };
  // The deepest element at a point of the window, through shadow roots and same-origin frames.
  const hitAt = (x, y) => {
    let root = document, found = null;
    for (let i = 0; i < 40; i++) {
      const o = offsetOf(root.ownerDocument || root);
      const hit = root.elementFromPoint ? root.elementFromPoint(x - o.x, y - o.y) : null;
      if (!hit || hit === found) return found;
      found = hit;
      const inner = hit.shadowRoot || (isFrame(hit) ? frameDoc(hit) : null);
      if (!inner) return found;
      root = inner;
    }
    return found;
  };
  const roleOf = (el) => {
    const tag = el.tagName.toLowerCase();
    return el.getAttribute('role') || (tag === 'a' ? 'link' : tag === 'input' ? (el.type || 'text') : tag);
  };
  // What else a line says: never a value or whether something is checked.
  const stateOf = (el) => {
    const out = [];
    if (el.matches(':disabled') || el.getAttribute('aria-disabled') === 'true') out.push('disabled');
    const open = el.getAttribute('aria-expanded');
    if (open === 'true') out.push('expanded');
    if (open === 'false') out.push('collapsed');
    // Whole and last: the browser hides its secrets and cuts it (AgentStateText).
    if (opts.urls && el.tagName === 'A' && el.href) out.push('-> ' + String(el.href).slice(0, 2048));
    return out.join(' ');
  };
  const old = window.__rioAgentRefs;
  const root = opts.root && old && old.get(opts.root) ? old.get(opts.root).el.deref() : null;
  if (opts.root && (!root || !root.isConnected)) return { error: 'That ref is gone. Take a new snapshot.' };
  const inside = (el) => { for (let n = el; n; n = parentOf(n) || (n.ownerDocument !== document &&
    n.ownerDocument.defaultView && n.ownerDocument.defaultView.frameElement)) if (n === root) return true; return false; };
  const onScreen = (el, r) => {
    const o = offsetOf(el.ownerDocument);
    return r.bottom + o.y > 0 && r.right + o.x > 0 && r.top + o.y < innerHeight && r.left + o.x < innerWidth;
  };
  const ids = window.__rioAgentIds || (window.__rioAgentIds = { of: new WeakMap(), last: 0 });
  const defaults = new Map();
  const refs = new Map();
  const out = [];
  const shown = [];
  let cut = false;
  const whole = each((el) => {
    if (!el.matches(sel) || el.type === 'hidden') return true;
    if (out.length >= 1500) { cut = true; return false; }
    const r = el.getBoundingClientRect();
    if (r.width === 0 && r.height === 0) return true;
    let ref = ids.of.get(el);
    if (!ref) ids.of.set(el, ref = 'e' + (++ids.last));
    const facts = factsOf(el, defaults);
    refs.set(ref, { el: new WeakRef(el), facts });
    out.push([ref, roleOf(el), facts, stateOf(el)]);
    if ((!root || inside(el)) && (!opts.visible || onScreen(el, r))) shown.push(ref);
    return true;
  });
  // The page's own facts: its password and card fields, in shadow roots and same-origin frames too, and its frames'
  // hosts (a payment provider's frame).
  const pageOf = () => {
    const facts = { password: false, payment: false, frames: [] };
    each((el) => {
      if (el.tagName === 'INPUT') {
        if (el.type === 'password') facts.password = true;
        else if ((el.getAttribute('autocomplete') || '').startsWith('cc-')) facts.payment = true;
      } else if (isFrame(el) && el.getAttribute('src') && facts.frames.length < 30) {
        try { facts.frames.push(new URL(el.src, location.href).hostname); } catch (e) {}
      }
      return true;
    });
    return facts;
  };
  window.__rioAgentRefs = refs;
  window.__rioAgentGen = gen;
  window.__rioAgentLib = {
    facts: (el) => factsOf(el, new Map()),
    page: pageOf,
    // The control an element belongs to: its closest snapshot element, out of shadow roots too.
    control: (el) => closest(el, sel),
    refOf: (el) => ids.of.get(el) || '',
    hitAt,
    offsetOf,
    parentOf,
    each,
    editing,
    typed,
    // Every window whose events this page can see: its own and its same-origin frames'.
    windows: () => {
      const all = [window];
      each((el) => {
        const doc = isFrame(el) ? frameDoc(el) : null;
        if (doc && doc.defaultView) all.push(doc.defaultView);
        return true;
      });
      return all;
    }
  };
  const blocked = window.__rioAgentBlocked || 0;
  window.__rioAgentBlocked = 0;
  return Object.assign({ refs: out, shown, cut: cut || !whole, blocked, title: document.title.slice(0, 200) }, pageOf());
}))JS";

// The page's text for the read tool, in reading order, with the refs of a new snapshot (`snapshot` is kSnapshotScript)
// inline: [e2 link] before a control's own text, or [e3 text "Email"] for a control with none. One block per line: "# "
// for a heading, "- " for a list item, a table row's cells joined by " | " (an empty cell keeps its place). It walks
// the composed tree, open shadow roots and same-origin frames included; a cross-origin frame is named, never read here.
// What isn't rendered is left out. The rule is the snapshot's: no field's value and no editable content, so inputs,
// selects, textareas, editable regions and custom text boxes show only their ref and name, and a designMode document
// gives no text. Text the page wrote like a ref is escaped (\[e2), so only Rio's own refs read as refs. It stops at
// `max` characters, 150000 elements or 3 seconds and says so with `cut`. A frame's refs carry its `prefix` ([f1e2 link]);
// `bare` leaves them out ([link]), for a frame nothing can act in. scripts/chromium/agent-read.test.ts runs it in jsdom.
const char16_t kReadScript[] = uR"JS(((snapshot, gen, max, bare, prefix) => {
  const page = snapshot(gen, {});
  const info = new Map(page.refs.map((r) => [r[0], { role: r[1], name: r[2][0] }]));
  const refOf = new Map();
  for (const [ref, held] of window.__rioAgentRefs) {
    const el = held.el.deref();
    if (el) refOf.set(el, ref);
  }
  const editable = '[contenteditable]:not([contenteditable="false" i])';
  const unread = new Set(['script', 'style', 'noscript', 'template', 'head', 'title', 'desc', 'metadata', 'defs',
    'option', 'optgroup', 'datalist', 'object', 'embed', 'video', 'audio', 'canvas', 'map']);
  const fieldRoles = new Set(['textbox', 'searchbox', 'combobox', 'spinbutton']);
  const cellRoles = new Set(['cell', 'gridcell', 'columnheader', 'rowheader']);
  // Marks Rio's own refs until a line is done, so the page's text can't pass for one.
  const mark = '';
  const deadline = performance.now() + 3000;
  const lines = [];
  let line = '', lead = '', size = 0, seen = 0, cut = false, cells = 0, lists = 0, row = null;
  const flush = () => {
    const text = line.replace(/[ \t]+/g, ' ').trim().replace(/\[(?=(?:f\d+)?e\d)/g, '\\[').split(mark).join('[');
    line = '';
    if (!text) return;
    const whole = lead + text;
    lead = '';
    lines.push(whole.slice(0, Math.max(0, max - size)));
    size += whole.length + 1;
    if (size >= max) cut = true;
  };
  const brk = () => { if (cells) line += ' '; else flush(); };
  const clean = (s) => s.split(mark).join('');
  const addText = (node, style) => {
    if (style.visibility !== 'visible') return;
    const ws = style.whiteSpace || '';
    if (ws.startsWith('pre') || ws === 'break-spaces') {
      clean(node.data).split('\n').forEach((part, i) => { if (i) brk(); line += part; });
    } else {
      line += clean(node.data).replace(/\s+/g, ' ');
    }
  };
  const walk = (el, depth) => {
    if (cut) return;
    if (depth > 400 || ++seen > 150000 || performance.now() > deadline) { cut = true; return; }
    const tag = el.localName;
    if (unread.has(tag)) return;
    const style = getComputedStyle(el);
    if (style.display === 'none' || (el.checkVisibility && !el.checkVisibility())) return;
    if (tag === 'br') { brk(); return; }
    const role = (el.getAttribute('role') || '').toLowerCase();
    const display = style.display;
    const isRow = tag === 'tr' || role === 'row' || display === 'table-row';
    const isCell = tag === 'td' || tag === 'th' || cellRoles.has(role) || display === 'table-cell';
    const level = /^h[1-6]$/.test(tag) ? Number(tag[1]) : role === 'heading' ?
      Math.min(6, Math.max(1, parseInt(el.getAttribute('aria-level'), 10) || 2)) : 0;
    const isItem = tag === 'li' || role === 'listitem';
    const isList = tag === 'ul' || tag === 'ol' || role === 'list';
    const inline = display.startsWith('inline') || display === 'contents';
    const field = tag === 'input' || tag === 'textarea' || tag === 'select' || fieldRoles.has(role) ||
      el.isContentEditable === true || el.matches(editable);
    const outerRow = row;
    if (isRow) { brk(); row = { n: 0 }; }
    else if (isCell) { line += row ? (row.n++ ? ' | ' : '') : ' '; cells++; }
    else if (!inline) brk();
    else if (display.startsWith('inline-')) line += ' ';
    if (level && !cells) { brk(); lead = '#'.repeat(level) + ' '; }
    if (isItem && !cells) { brk(); lead = '  '.repeat(Math.max(0, lists - 1)) + '- '; }
    if (isList) lists++;
    const ref = refOf.get(el);
    if (ref && info.has(ref)) {
      const { role: kind, name } = info.get(ref);
      const shown = !field && /\S/.test(el.textContent || '');
      // The role and name are the page's (role, aria-label, placeholder, title): cleaned like its text.
      line += ' ' + mark + (bare ? '' : (prefix || '') + ref + ' ') + clean(String(kind)) + (shown || !name ? '' : ' ' + JSON.stringify(clean(String(name)))) +
        '] ';
    }
    if (tag === 'img') {
      const alt = (el.getAttribute('alt') || '').trim();
      if (alt) line += ' (image: ' + clean(alt).replace(/\s+/g, ' ') + ') ';
    } else if (tag === 'iframe' || tag === 'frame') {
      let doc = null;
      try { doc = el.contentDocument; } catch (e) {}
      brk();
      if (doc && doc.body && doc.designMode !== 'on') {
        walk(doc.body, depth + 1);
      } else if (!doc) {
        const box = el.getBoundingClientRect();
        let host = '';
        try { host = new URL(el.src, location.href).hostname; } catch (e) {}
        if (host && box.width > 1 && box.height > 1) line += '(frame from ' + clean(host) + ', not read)';
      }
      brk();
    } else if (!field) {
      const assigned = tag === 'slot' && el.assignedNodes ? el.assignedNodes({ flatten: true }) : [];
      const kids = assigned.length ? assigned : (el.shadowRoot || el).childNodes;
      for (const node of kids) {
        if (cut) break;
        if (node.nodeType === 3) addText(node, style);
        else if (node.nodeType === 1) walk(node, depth + 1);
      }
    }
    if (isList) lists--;
    if (isRow) { row = outerRow; brk(); }
    else if (isCell) cells--;
    else if (!inline) brk();
    else if (display.startsWith('inline-')) line += ' ';
    if ((level || isItem) && !cells) { brk(); lead = ''; }
  };
  try {
    if (document.body && document.designMode !== 'on') walk(document.body, 0);
  } catch (e) {
    cut = true;
  }
  cells = 0;
  flush();
  if (page.refs.length >= 1500 && !bare) lines.push('[Only the first 1500 controls have refs.]');
  return Object.assign(page, { text: lines.join('\n'), cut });
}))JS";

// What Rio reads in a frame of the page's site that the page's own scripts can't (another origin): its controls' lines,
// its text when `max` is given, and its facts for the pause check. Runs in that frame's own document, once per frame.
// Its refs are its own: `prefix` ("f1") tells them from the page's, and is empty for a frame nothing can act in. A frame
// with no size says nothing, since the user can't see it.
const char16_t kFrameScript[] = uR"JS(((snapshot, read, gen, max, urls, prefix) =>
  innerWidth <= 1 || innerHeight <= 1 ? { hidden: true } :
    max ? read(snapshot, gen, max, !prefix, prefix) : snapshot(gen, { urls })))JS";

// Before a paused action shows its card, pins the element its ref names in the snapshot the check used (token `gen`)
// under the pause's id, so Continue acts on that element even if refs change, and returns the element's facts as they
// are now: the browser checks those again and builds the card from them. A drag pins the ref it drops on (`to`) too.
// Arguments are JSON literals.
const char16_t kPinScript[] = uR"JS(((ref, gen, pin, to) => {
  if (!gen || window.__rioAgentGen !== gen) return { ok: false, error: 'The page changed. Take a new snapshot.' };
  const pins = window.__rioAgentPinned || (window.__rioAgentPinned = new Map());
  const take = (ref, pin) => {
    const held = window.__rioAgentRefs && window.__rioAgentRefs.get(ref);
    const el = held && held.el.deref();
    if (!el || !el.isConnected) return null;
    const facts = window.__rioAgentLib.facts(el);
    while (pins.size >= 50) pins.delete(pins.keys().next().value);
    pins.set(pin, { el: new WeakRef(el), facts });
    return facts;
  };
  // Scrolling the page names no element.
  const facts = ref ? take(ref, pin) : ['', false, false, false, '', false, ''];
  const toFacts = to ? take(to, pin + '/to') : null;
  if (!facts || (to && !toFacts)) return { ok: false, error: 'That ref is gone. Take a new snapshot.' };
  return toFacts ? { ok: true, facts, toFacts } : { ok: true, facts };
}))JS";

// Finds the element for an action; the arguments are JSON literals. With `pin` (a paused action the user allowed), only
// the element pinned under it, once; else the ref in snapshot `gen`. When the element's facts differ from those the
// check saw (the card's, or the snapshot's), nothing is done and the browser checks again. fill, select and scroll act
// here, after the page's own facts are compared with those the check saw (`opts.page`). The others only bring the
// element into view and focus it, then the browser sends trusted mouse or key input, so pages get pointerdown,
// mousedown, user activation and the keys' default actions. An element under another one is refused. That input reaches
// the main frame's widget only, never another process's frame (the browser forwards it to the main frame's
// RenderWidgetHost, not through the input router), and a guard catches what the page moves in before it lands: until
// the last click or the sent keys' last keyup (`code`), wherever it lands, or a time limit, an event of that input whose
// target is not the element (another element moved under the point, an iframe's owner, focus moved away) is cancelled
// before the page sees it, and so is one inside the element that belongs to another control in it (a submit button in a
// clickable wrapper): that control has its own ref, its own facts and its own check. The next snapshot reports how many
// were cancelled (`blocked`). The page's own facts come back too, so a payment frame or a password field added since the
// snapshot is checked before any input. For an action in a frame of another origin the script runs in that frame, and in
// the page before it with the op `cover`: the page's own facts come back, and every event of the input that lands in the
// page instead is cancelled until `uncover` or `opts.ms` is over.
const char16_t kActScript[] = uR"JS(((ref, op, text, gen, pin, code, opts) => {
  opts = opts || {};
  if (op === 'uncover') {
    if (window.__rioAgentGuardOff) window.__rioAgentGuardOff();
    return { ok: true };
  }
  const lib = window.__rioAgentLib;
  const stale = { ok: false, error: 'The page changed. Take a new snapshot.' };
  if (!lib) return stale;
  const find = (ref, pin) => {
    if (pin) {
      const pins = window.__rioAgentPinned;
      const held = pins && pins.get(pin);
      if (pins) pins.delete(pin);
      return held;
    }
    return window.__rioAgentRefs && window.__rioAgentRefs.get(ref);
  };
  if (!pin && (!gen || window.__rioAgentGen !== gen)) return stale;
  const gone = { ok: false, error: pin ? 'The element you allowed is gone from the page. Nothing was done.' :
                                         'That ref is gone. Take a new snapshot.' };
  const live = (held) => {
    const el = held && held.el.deref();
    return el && el.isConnected ? el : null;
  };
  const held = ref ? find(ref, pin) : null;
  const el = live(held);
  if (ref && !el) return gone;
  const heldTo = opts.to ? find(opts.to, pin && pin + '/to') : null;
  const to = live(heldTo);
  if (opts.to && !to) return gone;
  // Checked before focus and again after, since a focus handler can relabel or move the element.
  const changed = () => [[el, held], [to, heldTo]].some(([e, h]) =>
    e && JSON.stringify(lib.facts(e)) !== JSON.stringify(h.facts));
  const moved = { ok: false, changed: true, error: 'The page changed. Nothing was done.' };
  if (changed()) return moved;
  // For what acts here: a password or card field or a frame the check didn't see sends it back to the browser first.
  const unseen = () => {
    if (pin || !opts.page) return null;
    const now = lib.page();
    return (now.password && !opts.page.password) || (now.payment && !opts.page.payment) ||
      now.frames.some((f) => !opts.page.frames.includes(f)) ? now : null;
  };
  const targetOf = (e) => (e.composedPath && e.composedPath()[0]) || e.target;
  // Cancels each of `types` that `mine` refuses, in the capture phase of every window of the page. `last` ends it: the
  // `count`th keyup (of the sent key's `code` when there is one) or click wherever it lands, since a default action can
  // move focus first (Tab's keyup reaches the next field), or the task after the `count`th mouseup, once the click it
  // makes is dispatched. A new action's guard ends the last one's.
  const guard = (types, last, mine, count, ms) => {
    if (window.__rioAgentGuardOff) window.__rioAgentGuardOff();
    window.__rioAgentBlocked = 0;
    const windows = lib.windows();
    let ends = count, ups = count;
    const stop = (e) => {
      if (!mine(e)) {
        window.__rioAgentBlocked = (window.__rioAgentBlocked || 0) + 1;
        e.preventDefault();
        e.stopImmediatePropagation();
      }
      if (e.type === last && (last !== 'keyup' || !code || e.code === code)) {
        if (--ends <= 0) off();
      } else if (e.type === 'mouseup' && --ups <= 0) {
        setTimeout(off, 0);
      }
    };
    // The page gets a right click, but its own menu or none: Rio's would open over what the person is doing.
    const noMenu = (e) => e.preventDefault();
    const off = () => {
      for (const w of windows) {
        types.forEach((t) => w.removeEventListener(t, stop, true));
      }
      if (window.__rioAgentGuardOff === off) window.__rioAgentGuardOff = null;
    };
    for (const w of windows) {
      types.forEach((t) => w.addEventListener(t, stop, true));
      if (opts.button === 'right') {
        w.addEventListener('contextmenu', noMenu, false);
        setTimeout(() => w.removeEventListener('contextmenu', noMenu, false), ms);
      }
    }
    window.__rioAgentGuardOff = off;
    setTimeout(off, ms);
  };
  if (op === 'cover') {
    if (opts.ms) {
      guard(['pointerdown', 'mousedown', 'pointerup', 'mouseup', 'click', 'auxclick', 'dblclick', 'contextmenu', 'drop',
        'keydown', 'keypress', 'keyup', 'beforeinput'], '', () => false, Infinity, opts.ms);
    }
    return { ok: true, page: lib.page() };
  }
  // A point of the window where the element, and no other control, takes the mouse.
  const pointOf = (e) => {
    const o = lib.offsetOf(e.ownerDocument), box = e.getBoundingClientRect();
    if (box.width === 0 && box.height === 0) return { error: 'That ref is not visible.' };
    // A link over two lines has nothing at its box's middle: its pieces are tried too.
    let other = null;
    for (const r of [box, ...Array.from(e.getClientRects()).slice(0, 5)]) {
      const x = o.x + r.left + r.width / 2, y = o.y + r.top + r.height / 2;
      const hit = lib.hitAt(x, y);
      const control = hit && lib.control(hit);
      if (!hit || control === e) return { x, y };
      other = other || control;
    }
    const name = other && lib.refOf(other);
    return { error: name ? 'Another control is on top of that ref: ' + name + '. Use its ref, or take a new snapshot.' :
                           'Something covers that ref. Take a new snapshot.' };
  };
  const fire = (e) => {
    e.dispatchEvent(new Event('input', { bubbles: true, composed: true }));
    e.dispatchEvent(new Event('change', { bubbles: true }));
  };
  if (op === 'scroll') {
    const now = unseen();
    if (now) return Object.assign({ page: now }, moved);
    const top = document.scrollingElement || document.documentElement;
    const room = (e) => e.scrollHeight > e.clientHeight + 1 || e.scrollWidth > e.clientWidth + 1;
    const scrolls = (e) => e === e.ownerDocument.scrollingElement ||
      /auto|scroll/.test(((s) => s.overflowX + ' ' + s.overflowY)(e.ownerDocument.defaultView.getComputedStyle(e)));
    let box = null;
    for (let e = el; e && !box; e = lib.parentOf(e)) if (room(e) && scrolls(e)) box = e;
    if (el && !text) {
      el.scrollIntoView({ block: 'center', inline: 'center', behavior: 'instant' });
    } else {
      if (!box && !el && !room(top)) {
        // An app that scrolls a pane, not the page: the biggest one.
        let area = 0;
        lib.each((e) => {
          const size = e.clientWidth * e.clientHeight;
          if (size > area && room(e) && scrolls(e)) { area = size; box = e; }
          return true;
        });
      }
      box = box || top;
      const x = { left: -1, right: 1 }[text] || 0, y = { up: -1, down: 1 }[text] || 0;
      if (text === 'top' || text === 'bottom') {
        box.scrollTo({ top: text === 'top' ? 0 : box.scrollHeight, behavior: 'instant' });
      } else {
        box.scrollBy({ left: x * (opts.amount || box.clientWidth * 0.8), top: y * (opts.amount || box.clientHeight * 0.8),
          behavior: 'instant' });
      }
    }
    box = box || top;
    return { ok: true, at: Math.round(box.scrollTop), of: Math.max(0, Math.round(box.scrollHeight - box.clientHeight)) };
  }
  el.scrollIntoView({ block: 'center', inline: 'center', behavior: 'instant' });
  if (op !== 'hover') el.focus({ preventScroll: true });
  if (changed()) return moved;
  if (op === 'click' || op === 'hover') {
    const at = pointOf(el);
    if (at.error) return { ok: false, error: at.error };
    if (op === 'click') {
      const right = opts.button === 'right';
      guard(['pointerdown', 'mousedown', 'pointerup', 'mouseup', 'click', 'auxclick', 'dblclick', 'contextmenu'],
        right || opts.button === 'middle' ? 'auxclick' : 'click', (e) => lib.control(targetOf(e)) === el,
        opts.count || 1, 2000);
    }
    return { ok: true, x: at.x, y: at.y, facts: held.facts, page: lib.page() };
  }
  if (op === 'drag') {
    const from = pointOf(el);
    if (from.error) return { ok: false, error: from.error };
    let end = null, onto = to;
    if (to) {
      // Any part of where it drops will do: a drop zone holds other controls.
      const o = lib.offsetOf(to.ownerDocument), r = to.getBoundingClientRect();
      end = { x: o.x + r.left + r.width / 2, y: o.y + r.top + r.height / 2 };
    } else {
      end = { x: from.x + (opts.dx || 0), y: from.y + (opts.dy || 0) };
      const hit = lib.hitAt(end.x, end.y);
      onto = hit && lib.control(hit);
    }
    if (end.x < 0 || end.y < 0 || end.x > innerWidth || end.y > innerHeight) {
      return { ok: false, error: 'Both ends of a drag must fit on the screen. Scroll, or drag a shorter way.' };
    }
    // The guard sees no event in a frame from elsewhere, so nothing is dropped there.
    const last = lib.hitAt(end.x, end.y);
    if (last && /^(IFRAME|FRAME|OBJECT|EMBED)$/.test(last.tagName)) {
      return { ok: false, error: 'That drag ends in a frame from another site. Ask the user with handoff.' };
    }
    const within = (n, box) => { for (; n; n = lib.parentOf(n)) if (n === box) return true; return false; };
    guard(['pointerdown', 'mousedown', 'click', 'drop'], 'click', (e) => {
      const t = targetOf(e);
      if (e.type === 'pointerdown' || e.type === 'mousedown') return lib.control(t) === el;
      if (e.type === 'drop') return !to || within(t, to);
      return within(t, el) || (!!onto && lib.control(t) === onto);
    }, 1, 5000);
    return { ok: true, x: from.x, y: from.y, toX: end.x, toY: end.y, facts: held.facts,
      toFacts: onto && onto !== el ? lib.facts(onto) : null, page: lib.page() };
  }
  if (op === 'fill' || op === 'select') {
    const now = unseen();
    if (now) return Object.assign({ page: now }, moved);
    const view = el.ownerDocument.defaultView;
    if (op === 'select') {
      if (el.tagName !== 'SELECT') {
        return { ok: false, error: 'That ref is not a list of options. Click it, then click the option it shows.' };
      }
      const options = Array.from(el.options), want = text.trim().toLowerCase();
      const label = (o) => (o.label || o.text || '').replace(/\s+/g, ' ').trim();
      const found = options.find((o) => o.value === text) || options.find((o) => label(o).toLowerCase() === want) ||
        ((some) => (some.length === 1 ? some[0] : null))(options.filter((o) => want && label(o).toLowerCase().includes(want)));
      if (!found || found.disabled) {
        return { ok: false, error: (found ? 'That option is disabled.' : 'No option by that name.') + ' The options: ' +
          options.slice(0, 30).map((o) => JSON.stringify(label(o).slice(0, 60))).join(', ') +
          (options.length > 30 ? ' and ' + (options.length - 30) + ' more' : '') };
      }
      found.selected = true;
      fire(el);
      return { ok: true };
    }
    if (el.isContentEditable) {
      el.textContent = text;
    } else {
      if (el.type === 'file') return { ok: false, error: 'That ref takes a file. Use upload.' };
      const proto = { TEXTAREA: 'HTMLTextAreaElement', SELECT: 'HTMLSelectElement', INPUT: 'HTMLInputElement' }[el.tagName];
      const setter = proto && Object.getOwnPropertyDescriptor(view[proto].prototype, 'value');
      if (!setter || !setter.set) return { ok: false, error: 'That ref is not a field.' };
      setter.set.call(el, text);
    }
    fire(el);
    return { ok: true };
  }
  // Keys go to the element itself, never a field inside it whose Enter submits a form the check didn't see. A shadow
  // host is the document's active element while focus is in its shadow.
  if (el.getRootNode().activeElement !== el || (el.shadowRoot && el.shadowRoot.activeElement)) {
    return { ok: false, error: 'That ref cannot take keys.' };
  }
  if (op === 'type') {
    // The caret goes after what is there, or all of it is selected to be typed over. No value is read back.
    if (el.isContentEditable) {
      const s = el.ownerDocument.getSelection();
      s.selectAllChildren(el);
      if (!opts.clear) s.collapseToEnd();
    } else if (opts.clear && el.select) {
      el.select();
    } else if (el.setSelectionRange) {
      try { el.setSelectionRange(1e9, 1e9); } catch (e) {}
    } else if (!el.matches('[role=textbox],[role=searchbox],[role=combobox]')) {
      return { ok: false, error: 'That ref is not a field.' };
    }
  }
  guard(['keydown', 'keypress', 'keyup', 'beforeinput'], 'keyup', (e) => targetOf(e) === el, opts.count || 1,
    2000 + 20 * (opts.count || 1));
  return { ok: true, facts: held.facts, page: lib.page() };
}))JS";

// Whether the page shows `text` and an element `selector` matches, for wait. Never says anything about a field: text
// typed into one, editable content and what a custom text box shows are left out, and the browser takes only selectors
// that can't ask for a value (IsAgentSelector).
const char16_t kWaitScript[] = uR"JS(((text, selector) => {
  const editable = '[contenteditable]:not([contenteditable="false" i])';
  const skip = 'script,style,noscript,template,textarea,select,input,' + editable +
    ',[role=textbox],[role=searchbox],[role=combobox],[role=spinbutton]';
  const shows = (el) => {
    const r = el.getBoundingClientRect();
    return (r.width > 0 || r.height > 0) && (!el.checkVisibility || el.checkVisibility({ checkVisibilityCSS: true }));
  };
  const end = performance.now() + 1500;
  const want = text.replace(/\s+/g, ' ').trim().toLowerCase();
  let words = '', found = false, bad = false;
  const walk = (root, depth) => {
    if (depth > 40 || performance.now() > end) return;
    if (selector && !found) {
      try { found = Array.from(root.querySelectorAll(selector)).some(shows); } catch (e) { bad = true; }
    }
    const doc = root.ownerDocument || root;
    if (doc.designMode === 'on') return;
    const it = doc.createTreeWalker(root, 5, (n) => (n.nodeType === 1 && n.matches(skip) ? 2 : 1));
    for (let n = it.nextNode(); n; n = it.nextNode()) {
      if (n.nodeType === 3) {
        if (want && n.data.trim() && n.parentElement && !shows(n.parentElement)) continue;
        words += n.data;
        continue;
      }
      if (n.shadowRoot) walk(n.shadowRoot, depth + 1);
      if (n.tagName === 'IFRAME' || n.tagName === 'FRAME') {
        let inner = null;
        try { inner = n.contentDocument; } catch (e) {}
        if (inner) walk(inner, depth + 1);
      }
    }
  };
  walk(document, 0);
  if (bad) return { error: 'That is not a CSS selector.' };
  return { text: !!want && words.replace(/\s+/g, ' ').toLowerCase().includes(want), element: found };
}))JS";

// One ref's box in the page and its computed styles, `names` or the usual ones. Computed styles hold no field's value.
const char16_t kStylesScript[] = uR"JS(((ref, gen, names) => {
  if (!gen || window.__rioAgentGen !== gen) return { error: 'The page changed. Take a new snapshot.' };
  const held = window.__rioAgentRefs.get(ref);
  const el = held && held.el.deref();
  if (!el || !el.isConnected) return { error: 'That ref is gone. Take a new snapshot.' };
  const usual = ['display', 'position', 'visibility', 'opacity', 'z-index', 'width', 'height', 'margin', 'padding',
    'border', 'border-radius', 'box-shadow', 'color', 'background-color', 'background-image', 'font-family', 'font-size',
    'font-weight', 'line-height', 'letter-spacing', 'text-align', 'overflow', 'flex', 'flex-direction', 'gap',
    'justify-content', 'align-items', 'grid-template-columns', 'transform', 'transition', 'cursor'];
  const style = el.ownerDocument.defaultView.getComputedStyle(el);
  const o = window.__rioAgentLib.offsetOf(el.ownerDocument), r = el.getBoundingClientRect();
  return {
    box: [o.x + r.left + scrollX, o.y + r.top + scrollY, r.width, r.height].map((n) => Math.round(n * 10) / 10),
    styles: (names.length ? names : usual).map((n) => [n, String(style.getPropertyValue(n)).slice(0, 300)])
      .filter(([, v]) => v !== '')
  };
}))JS";

// What a screenshot covers, in the page's own CSS pixels: one ref's box, or the whole page.
const char16_t kBoxScript[] = uR"JS(((ref, gen) => {
  if (!ref) {
    const top = document.scrollingElement || document.documentElement;
    return { x: 0, y: 0, width: Math.max(top.scrollWidth, innerWidth), height: Math.max(top.scrollHeight, innerHeight) };
  }
  if (!gen || window.__rioAgentGen !== gen) return { error: 'The page changed. Take a new snapshot.' };
  const held = window.__rioAgentRefs.get(ref);
  const el = held && held.el.deref();
  if (!el || !el.isConnected) return { error: 'That ref is gone. Take a new snapshot.' };
  el.scrollIntoView({ block: 'center', inline: 'center', behavior: 'instant' });
  const o = window.__rioAgentLib.offsetOf(el.ownerDocument), r = el.getBoundingClientRect();
  if (r.width < 1 || r.height < 1) return { error: 'That ref is not visible.' };
  // `seen`: the part of it in this window, from the window's own corner, for a frame whose place the browser knows.
  const left = Math.max(0, o.x + r.left), top = Math.max(0, o.y + r.top);
  return { x: o.x + r.left + scrollX, y: o.y + r.top + scrollY, width: r.width, height: r.height,
    seen: { x: left, y: top, width: Math.min(innerWidth, o.x + r.right) - left,
      height: Math.min(innerHeight, o.y + r.bottom) - top } };
}))JS";

}  // namespace clu
