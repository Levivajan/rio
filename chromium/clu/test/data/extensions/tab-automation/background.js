/* global chrome */
// The calls a browser-automation extension makes, in its order. Every step records what it got; the browser
// test checks each one succeeded and that every call saw the id the create call returned.
async function step(steps, name, fn) {
  try {
    const value = await fn();
    steps.push({name, ok: true});
    return value;
  } catch (e) {
    steps.push({name, ok: false, error: String(e && e.message || e)});
    throw e;
  }
}

// `createUrl` is the URL of the create calls (undefined for none: Chromium's new-tab page), `nextUrl` a page of the
// test server for tabs.update and the script.
globalThis.runSequence = async (createUrl, nextUrl) => {
  const steps = [];
  const out = {steps};
  try {
    const win = await step(steps, 'windows.create', () =>
        chrome.windows.create(createUrl === undefined ? {focused: false} : {focused: false, url: createUrl}));
    out.windowId = win.id;
    out.windowTabId = win.tabs && win.tabs.length ? win.tabs[0].id : -1;
    const tab = await step(steps, 'tabs.create', () =>
        chrome.tabs.create(createUrl === undefined ? {windowId: win.id, active: true}
                                                   : {windowId: win.id, active: true, url: createUrl}));
    out.tabId = tab.id;
    const got = await step(steps, 'tabs.get', () => chrome.tabs.get(tab.id));
    out.getId = got.id;
    const windowTab = await step(steps, 'tabs.get(window tab)', () => chrome.tabs.get(out.windowTabId));
    out.windowTabGetId = windowTab.id;
    const found = await step(steps, 'tabs.query', () => chrome.tabs.query({windowId: win.id}));
    out.queryIds = found.map(t => t.id);
    const groupId = await step(steps, 'tabs.group', () =>
        chrome.tabs.group({tabIds: [tab.id], createProperties: {windowId: win.id}}));
    out.groupId = groupId;
    const group = await step(steps, 'tabGroups.update', () =>
        chrome.tabGroups.update(groupId, {title: 'Automation', color: 'blue'}));
    out.groupTitle = group.title;
    out.groupColor = group.color;
    const grouped = await step(steps, 'tabs.get(grouped)', () => chrome.tabs.get(tab.id));
    out.groupedGroupId = grouped.groupId;
    const updated = await step(steps, 'tabs.update', () => chrome.tabs.update(tab.id, {url: nextUrl}));
    out.updateId = updated.id;
    await step(steps, 'tabs.onUpdated(complete)', () => new Promise((resolve) => {
      const done = (id, info) => {
        if (id === tab.id && info.status === 'complete') {
          chrome.tabs.onUpdated.removeListener(done);
          resolve();
        }
      };
      chrome.tabs.onUpdated.addListener(done);
      chrome.tabs.get(tab.id).then(t => {
        if (t.status === 'complete' && t.url === nextUrl) {
          chrome.tabs.onUpdated.removeListener(done);
          resolve();
        }
      });
    }));
    await step(steps, 'debugger.attach', () => chrome.debugger.attach({tabId: tab.id}, '1.3'));
    const evaluated = await step(steps, 'debugger.sendCommand', () =>
        chrome.debugger.sendCommand({tabId: tab.id}, 'Runtime.evaluate', {expression: '6 * 7', returnByValue: true}));
    out.debuggerValue = evaluated.result.value;
    await step(steps, 'debugger.detach', () => chrome.debugger.detach({tabId: tab.id}));
    const results = await step(steps, 'scripting.executeScript', () =>
        chrome.scripting.executeScript({target: {tabId: tab.id}, func: () => globalThis.location.href}));
    out.scriptUrl = results[0].result;
    const last = await step(steps, 'tabs.get(last)', () => chrome.tabs.get(tab.id));
    out.lastId = last.id;
    out.lastWindowId = last.windowId;
    // The window's own tab, navigated by the extension, is a tab like any other: tabs.query lists it.
    await step(steps, 'tabs.update(window tab)', () => chrome.tabs.update(out.windowTabId, {url: nextUrl}));
    out.windowTabQueried = await step(steps, 'tabs.query(window tab)', async () => {
      for (let i = 0; i < 100; i++) {
        const tabs = await chrome.tabs.query({windowId: win.id});
        if (tabs.some(t => t.id === out.windowTabId && t.url === nextUrl)) {
          return true;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }
      return false;
    });
    // The same tab, driven through the debugger (CDP Page.navigate) as automation extensions do: still listed.
    const cdpUrl = `${nextUrl}?cdp`;
    await step(steps, 'debugger.attach(window tab)', () => chrome.debugger.attach({tabId: out.windowTabId}, '1.3'));
    await step(steps, 'debugger.sendCommand(Page.navigate)', () =>
        chrome.debugger.sendCommand({tabId: out.windowTabId}, 'Page.navigate', {url: cdpUrl}));
    await step(steps, 'debugger.detach(window tab)', () => chrome.debugger.detach({tabId: out.windowTabId}));
    out.cdpQueried = await step(steps, 'tabs.query(Page.navigate)', async () => {
      for (let i = 0; i < 100; i++) {
        const tabs = await chrome.tabs.query({windowId: win.id});
        if (tabs.some(t => t.id === out.windowTabId && t.url === cdpUrl)) {
          return true;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }
      return false;
    });
  } catch (e) {
    out.error = String(e && e.message || e);
  }
  return out;
};

// The window's own tab, sent to `url` by tabs.update: the same id, listed by tabs.query. `createOptions` go to
// windows.create (no URL, so the window opens on the new-tab page Rio otherwise keeps hidden).
globalThis.claimWindowTab = async (createOptions, url) => {
  const out = {};
  try {
    const win = await chrome.windows.create(createOptions);
    out.windowId = win.id;
    out.windowTabId = win.tabs[0].id;
    const updated = await chrome.tabs.update(out.windowTabId, {url});
    out.updateId = updated.id;
    out.queried = false;
    for (let i = 0; i < 100 && !out.queried; i++) {
      const tabs = await chrome.tabs.query({windowId: win.id});
      out.queried = tabs.some(t => t.id === out.windowTabId && t.url === url);
      if (!out.queried) {
        await new Promise(resolve => setTimeout(resolve, 50));
      }
    }
    out.getId = (await chrome.tabs.get(out.windowTabId)).id;
  } catch (e) {
    out.error = String(e && e.message || e);
  }
  return out;
};

// A tab manager's listing: windows.getAll({populate: true}), the ids of every tab it names, or {error}.
globalThis.listAllWindows = async () => {
  try {
    const windows = await chrome.windows.getAll({populate: true});
    return {tabIds: windows.flatMap(w => (w.tabs || []).map(t => t.id))};
  } catch (e) {
    return {error: String(e && e.message || e)};
  }
};

// tabs.create with no URL in the window `windowId`: the tab's id.
globalThis.createBlank = async (windowId) => (await chrome.tabs.create({windowId})).id;

// Whether tabs.get and tabs.query still find the tab `id`.
globalThis.findTab = async (id) => {
  const out = {};
  try {
    const tab = await chrome.tabs.get(id);
    out.getId = tab.id;
    out.queried = (await chrome.tabs.query({windowId: tab.windowId})).some(t => t.id === id);
  } catch (e) {
    out.error = String(e && e.message || e);
  }
  return out;
};

// The New Tab Redirect pattern from a service worker: the next new-tab page that tabs.onCreated reports is sent to
// `url` by tabs.update. newTabRedirected() resolves with what tabs.update answered, or {timedOut: true}.
globalThis.armNewTabRedirect = async (url) => {
  globalThis.redirected = new Promise(resolve => {
    const listener = t => {
      if (t.pendingUrl !== 'chrome://newtab/' && t.url !== 'chrome://newtab/') {
        return;
      }
      chrome.tabs.onCreated.removeListener(listener);
      chrome.tabs.update(t.id, {url}).then(
          updated => resolve({updateId: updated.id}),
          e => resolve({error: String(e && e.message || e)}));
    };
    chrome.tabs.onCreated.addListener(listener);
    setTimeout(() => resolve({timedOut: true}), 5000);
  });
  return {armed: true};
};
globalThis.newTabRedirected = () => globalThis.redirected;

// A session manager's restore: chrome.sessions.restore() of the last closed window. Resolves with the restored
// window's id and how many tabs the answer listed, or {error}.
globalThis.restoreLastWindow = async () => {
  try {
    const closed = await chrome.sessions.getRecentlyClosed();
    const entry = closed.find(s => s.window);
    if (!entry) {
      return {error: 'no closed window'};
    }
    const restored = await chrome.sessions.restore(entry.window.sessionId);
    return {windowId: restored.window.id, tabCount: restored.window.tabs.length};
  } catch (e) {
    return {error: String(e && e.message || e)};
  }
};
