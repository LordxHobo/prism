// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Mouse shortcuts in web pages, like other browsers have. PrismBundle runs
// this in a JavaScript world of Prism's own in every frame, so pages can't
// see or change it, and only real clicks (not ones a page makes up) count:
//
//   middle-click a link            open it in a new tab, in the background
//   Ctrl+click a link              the same
//   Ctrl+Shift+click a link        open it in a new tab and switch to it
//   Shift+click a link             open it in a new window
//
// A page that handles the click itself (calls preventDefault) keeps it, as in
// other browsers. (Ctrl+wheel zoom is in BrowserWindow: WebKit passes it up
// to the window, and a wheel listener here would slow down scrolling.)

(function () {
  'use strict';

  if (!/^(https?|file):$/.test(location.protocol)) return;
  const native = window.__prismNative;
  if (typeof native !== 'function' || window.__prismMouse) return;
  Object.defineProperty(window, '__prismMouse', { value: true });

  // Answers aren't needed; __prismReceive just has to exist for them.
  if (!window.__prismReceive) {
    Object.defineProperty(window, '__prismReceive', { value: () => {} });
  }
  let nextCall = 1;
  function send(message) {
    try {
      native(JSON.stringify(message), nextCall++);
    } catch (e) {
      // Prism isn't listening (yet).
    }
  }

  // The link a click landed on, through shadow roots too.
  function linkOf(event) {
    const path = typeof event.composedPath === 'function' ? event.composedPath() : [event.target];
    for (const node of path) {
      if (!node || node.nodeType !== 1) continue;
      const name = node.localName;
      if ((name === 'a' || name === 'area') && node.hasAttribute('href')) return node;
      if (node === document.documentElement) break;
    }
    return null;
  }

  function linkURL(link) {
    let url;
    try {
      url = new URL(link.href, document.baseURI);
    } catch (e) {
      return '';
    }
    return /^https?:$/.test(url.protocol) ? url.href : '';
  }

  function handle(event, how) {
    if (!event.isTrusted || event.defaultPrevented) return;
    const link = linkOf(event);
    if (!link || link.hasAttribute('download')) return;
    const url = linkURL(link);
    if (!url) return;
    event.preventDefault();
    event.stopImmediatePropagation();
    send({ op: 'open', url, how });
  }

  // On window, bubbling: the page's own handlers come first and can still
  // take the click.
  window.addEventListener('auxclick', (event) => {
    if (event.button !== 1) return;
    handle(event, event.shiftKey ? 'foreground' : 'background');
  });
  window.addEventListener('click', (event) => {
    if (event.button !== 0 || event.altKey) return;
    if (event.ctrlKey || event.metaKey) handle(event, event.shiftKey ? 'foreground' : 'background');
    else if (event.shiftKey) handle(event, 'window');
  });
})();
