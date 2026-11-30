// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// View page source: the HTML Prism kept for the page (prism:source), with
// line numbers and light coloring. Everything is shown as text.
'use strict';

const id = new URLSearchParams(location.search).get('id') || '';
let page = null;
try {
  page = JSON.parse(window.prompt('prism:source\n' + id));
} catch (e) {
  page = null;
}

const source = document.getElementById('source');
if (!page) {
  document.getElementById('missing').hidden = false;
  document.getElementById('url').textContent = '';
} else {
  document.title = 'Source: ' + (page.title || page.url);
  document.getElementById('url').textContent = page.url;
  document.getElementById('url').title = page.url;
  source.hidden = false;

  // Coloring by a simple scan (tags, attributes, values, comments); very
  // long pages are shown plain so they open quickly.
  const colored = page.text.length < 1500000;
  const fragment = document.createDocumentFragment();
  let inComment = false;
  let inTag = false;
  let quote = '';
  function span(line, kind, text) {
    if (!text) return;
    if (!kind) {
      line.appendChild(document.createTextNode(text));
      return;
    }
    const element = document.createElement('span');
    element.className = kind;
    element.textContent = text;
    line.appendChild(element);
  }
  for (const text of page.text.split(/\r\n|\r|\n/)) {
    const line = document.createElement('span');
    line.className = 'line';
    if (!colored) {
      line.textContent = text;
    } else {
      let i = 0;
      while (i < text.length) {
        if (inComment) {
          const end = text.indexOf('-->', i);
          const stop = end < 0 ? text.length : end + 3;
          span(line, 'comment', text.slice(i, stop));
          if (end >= 0) inComment = false;
          i = stop;
        } else if (quote) {
          const end = text.indexOf(quote, i);
          const stop = end < 0 ? text.length : end + 1;
          span(line, 'value', text.slice(i, stop));
          if (end >= 0) quote = '';
          i = stop;
        } else if (inTag) {
          const match = /^(\s+|\/?>|[^\s=>"'\/]+|=|["']|\/)/.exec(text.slice(i));
          const part = match ? match[0] : text[i];
          if (part === '"' || part === "'") {
            quote = part;
            span(line, 'value', part);
          } else if (part.endsWith('>')) {
            inTag = false;
            span(line, 'tag', part);
          } else if (/^\s|^=$/.test(part)) {
            span(line, '', part);
          } else {
            span(line, 'attr', part);
          }
          i += part.length;
        } else if (text.startsWith('<!--', i)) {
          inComment = true;
        } else if (text[i] === '<' && /[a-zA-Z!\/?]/.test(text[i + 1] || '')) {
          const match = /^<[\/!?]?[^\s>\/]*/.exec(text.slice(i));
          span(line, 'tag', match[0]);
          inTag = true;
          i += match[0].length;
        } else {
          const next = text.indexOf('<', i + 1);
          const stop = next < 0 ? text.length : next;
          span(line, '', text.slice(i, stop));
          i = stop;
        }
      }
    }
    fragment.appendChild(line);
  }
  source.appendChild(fragment);
}

const wrap = document.getElementById('wrap');
wrap.addEventListener('change', () => source.classList.toggle('wrap', wrap.checked));
