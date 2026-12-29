/* global chrome */
// The override page sends its own tab on with chrome.tabs.update, the New Tab Redirect pattern.
chrome.tabs.getCurrent().then(tab => chrome.tabs.update(tab.id, {url: chrome.runtime.getURL('landing.html')}));
