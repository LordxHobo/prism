// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The assistant panel. The conversation lives here; Prism sends it to the
// model in Ollama (prism:send) and passes the answer back piece by piece
// through assistant.receive().

'use strict';

const $ = (id) => document.getElementById(id);

function ask(command, argument) {
  const answer = window.prompt('prism:' + command + (argument === undefined ? '' : '\n' + argument));
  if (answer === null || answer === undefined) return null;
  try {
    return JSON.parse(answer);
  } catch (e) {
    return null;
  }
}

const SYSTEM = 'You are the assistant built into Prism, a web browser. You run entirely on the user\'s own computer and have no internet access, '
  + 'so you can\'t look things up or open links. Answer clearly and to the point, using Markdown for lists and code. '
  + 'If you aren\'t sure of something, say so rather than guessing. Reply in the language the user writes in.';

const SUMMARY_PAGE = 'Summarize the web page below. Start with one sentence saying what it is, then give the main points as 3 to 7 short bullet points. '
  + 'Leave out navigation, ads, cookie notices and other clutter. Write the summary in the same language as the page.';
const SUMMARY_SELECTION = 'Summarize the text below, from a web page, in a few short bullet points. Write in the same language as the text.';

let state = { chat: true, page: false, model: '', title: '' };
let messages = [];   // [{role, content}] sent to the model
let current = null;  // the answer being written: { id, element, text }

// ---- Markdown (a safe subset: everything is escaped first) ---------------------------

function escapeHTML(text) {
  return text.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;').replace(/"/g, '&quot;');
}

function inline(text) {
  const codes = [];
  let html = escapeHTML(text).replace(/`([^`]+)`/g, (m, code) => {
    codes.push(code);
    return '\u0000' + (codes.length - 1) + '\u0000';
  });
  html = html.replace(/\[([^\]]+)\]\((https?:\/\/[^\s)]+)\)/g, (m, label, url) => '<a href="' + url + '">' + label + '</a>');
  html = html.replace(/(^|[\s(])(https?:\/\/[^\s<)]+[^\s<).,;:!?'"])/g, (m, before, url) => before + '<a href="' + url + '">' + url + '</a>');
  html = html.replace(/\*\*([^*]+)\*\*/g, '<strong>$1</strong>').replace(/__([^_]+)__/g, '<strong>$1</strong>');
  html = html.replace(/(^|[^*\w])\*([^*\s][^*]*)\*(?!\w)/g, '$1<em>$2</em>');
  return html.replace(/\u0000(\d+)\u0000/g, (m, index) => '<code>' + codes[Number(index)] + '</code>');
}

function markdown(text) {
  const lines = text.replace(/\r/g, '').split('\n');
  let html = '';
  let list = null; // 'ul' or 'ol'
  let paragraph = [];
  const flushParagraph = () => {
    if (paragraph.length) html += '<p>' + paragraph.map(inline).join('<br>') + '</p>';
    paragraph = [];
  };
  const closeList = () => {
    if (list) html += '</' + list + '>';
    list = null;
  };
  for (let i = 0; i < lines.length; ++i) {
    const line = lines[i];
    const fence = line.match(/^\s*```/);
    if (fence) {
      flushParagraph();
      closeList();
      const code = [];
      while (++i < lines.length && !/^\s*```/.test(lines[i])) code.push(lines[i]);
      html += '<pre><code>' + escapeHTML(code.join('\n')) + '</code></pre>';
      continue;
    }
    const heading = line.match(/^\s*#{1,6}\s+(.*)$/);
    const bullet = line.match(/^\s*[-*•]\s+(.*)$/);
    const numbered = line.match(/^\s*(\d+)[.)]\s+(.*)$/);
    if (heading) {
      flushParagraph();
      closeList();
      html += '<h3>' + inline(heading[1]) + '</h3>';
    } else if (bullet || numbered) {
      flushParagraph();
      const type = bullet ? 'ul' : 'ol';
      if (list !== type) {
        closeList();
        html += '<' + type + '>';
        list = type;
      }
      html += '<li>' + inline(bullet ? bullet[1] : numbered[2]) + '</li>';
    } else if (!line.trim()) {
      flushParagraph();
      closeList();
    } else {
      if (list && /^\s{2,}/.test(line)) {
        html = html.replace(/<\/li>$/, ' ' + inline(line.trim()) + '</li>');
        continue;
      }
      closeList();
      paragraph.push(line);
    }
  }
  flushParagraph();
  closeList();
  return html;
}

// ---- The log --------------------------------------------------------------------------

const log = $('log');

function scrollToEnd(force) {
  const nearEnd = log.scrollHeight - log.scrollTop - log.clientHeight < 80;
  if (force || nearEnd) log.scrollTop = log.scrollHeight;
}

function addUser(label, text) {
  $('empty').hidden = true;
  const element = document.createElement('div');
  element.className = 'message user';
  if (label) {
    const strong = document.createElement('span');
    strong.className = 'label';
    strong.textContent = label;
    element.appendChild(strong);
    if (text) element.appendChild(document.createTextNode('\n' + text));
  } else {
    element.textContent = text;
  }
  log.appendChild(element);
  scrollToEnd(true);
}

function addAssistant() {
  const element = document.createElement('div');
  element.className = 'message assistant';
  const status = document.createElement('div');
  status.className = 'status';
  status.textContent = 'Starting the model';
  element.appendChild(status);
  log.appendChild(element);
  scrollToEnd(true);
  return element;
}

function addActions(element, text) {
  const actions = document.createElement('div');
  actions.className = 'actions';
  const copy = document.createElement('button');
  copy.textContent = 'Copy';
  copy.addEventListener('click', () => {
    const area = document.createElement('textarea');
    area.value = text;
    document.body.appendChild(area);
    area.select();
    document.execCommand('copy');
    area.remove();
    copy.textContent = 'Copied';
    setTimeout(() => { copy.textContent = 'Copy'; }, 1500);
  });
  actions.appendChild(copy);
  element.appendChild(actions);
}

function showError(element, error) {
  element.textContent = '';
  const text = document.createElement('div');
  text.className = 'error';
  text.textContent = error;
  element.appendChild(text);
  if (/Settings/.test(error)) {
    const button = document.createElement('button');
    button.className = 'button secondary';
    button.textContent = 'Open Settings';
    button.addEventListener('click', () => ask('settings'));
    text.appendChild(document.createElement('br'));
    text.appendChild(button);
  }
}

function setBusy(busy) {
  $('send').hidden = busy;
  $('stop').hidden = !busy;
  $('summarize').disabled = busy;
  updateSend();
}

function updateSend() {
  $('send').disabled = !$('input').value.trim();
}

function start() {
  const element = addAssistant();
  const id = ask('send', JSON.stringify(messages));
  if (!id) {
    showError(element, 'Prism couldn\'t start the answer.');
    messages.pop();
    return;
  }
  current = { id, element, text: '' };
  setBusy(true);
}

function newChat() {
  if (current) ask('stop', String(current.id));
  current = null;
  messages = [];
  for (const element of [...log.querySelectorAll('.message')]) element.remove();
  $('empty').hidden = false;
  setBusy(false);
  render();
}

function summarize(data) {
  // A summary starts a new conversation about that page.
  newChat();
  const prompt = (data.selection ? SUMMARY_SELECTION : SUMMARY_PAGE)
    + '\n\nTitle: ' + (data.title || '(none)') + '\nAddress: ' + (data.url || '') + '\n\n' + (data.selection ? 'Text' : 'Page text') + ':\n' + data.text;
  messages = [{ role: 'system', content: SYSTEM }, { role: 'user', content: prompt }];
  addUser(data.selection ? 'Summarize the selection' : 'Summarize this page', data.title || data.url || '');
  start();
}

// ---- From Prism -------------------------------------------------------------------------

function render() {
  const root = document.documentElement;
  root.dataset.theme = state.theme || 'dark';
  root.dataset.palette = state.palette || 'default';
  if (/^#[0-9a-f]{6}$/i.test(state.accent || '')) root.style.setProperty('--accent', state.accent);
  else root.style.removeProperty('--accent');
  $('model').textContent = state.model || 'No model chosen';
  $('model').title = state.model ? 'Model: ' + state.model + ' (change it in Settings)' : 'Choose a model in Settings';
  $('composer').hidden = !state.chat;
  $('newChat').hidden = !state.chat;
  $('chooseModel').hidden = !!state.model;
  $('summarize').hidden = !state.page || !state.model;
  let text;
  if (!state.model) text = 'Choose the model to use, from the ones in Ollama or a new download.';
  else if (state.chat) text = state.page ? 'Ask anything, or summarize the page you\'re on.' : 'Ask anything.';
  else text = state.page ? 'Summarize the page you\'re on, or right-click any page and choose Summarize page.' : 'Right-click a page and choose Summarize page.';
  $('emptyText').textContent = text;
}

window.assistant = {
  receive(message) {
    if (message.type === 'state') {
      state = message;
      render();
    } else if (message.type === 'reading') {
      newChat();
      addUser('Summarize this page', message.title || '');
      const element = addAssistant();
      element.querySelector('.status').textContent = 'Reading the page';
      current = { id: 0, element, text: '' };
      setBusy(true);
    } else if (message.type === 'readError') {
      if (current && current.id === 0) {
        showError(current.element, message.error);
        current = null;
        setBusy(false);
      }
    } else if (message.type === 'summarize') {
      if (current && current.id === 0) current = null; // newChat() clears "Reading the page"
      summarize(message);
    } else if (!current || message.id !== current.id) {
      // An answer that was stopped.
    } else if (message.type === 'thinking') {
      const status = current.element.querySelector('.status');
      if (status) status.textContent = 'Thinking';
    } else if (message.type === 'text') {
      current.text += message.text;
      current.element.innerHTML = markdown(current.text);
      scrollToEnd(false);
    } else if (message.type === 'done') {
      const { element, text } = current;
      current = null;
      setBusy(false);
      if (message.error && !text) {
        showError(element, message.error);
        messages.pop();
        return;
      }
      if (!text) {
        element.textContent = '';
        const stopped = document.createElement('div');
        stopped.className = 'status';
        stopped.textContent = 'Stopped';
        element.appendChild(stopped);
        messages.pop();
        return;
      }
      messages.push({ role: 'assistant', content: text });
      element.innerHTML = markdown(text);
      if (message.error) {
        const error = document.createElement('div');
        error.className = 'error';
        error.textContent = message.error;
        element.appendChild(error);
      }
      addActions(element, text);
      scrollToEnd(false);
      if (state.chat) $('input').focus();
    }
  },
};

// ---- From the user --------------------------------------------------------------------

$('composer').addEventListener('submit', (event) => {
  event.preventDefault();
  const text = $('input').value.trim();
  if (!text || current) return;
  $('input').value = '';
  resizeInput();
  if (!messages.length) messages.push({ role: 'system', content: SYSTEM });
  messages.push({ role: 'user', content: text });
  addUser(null, text);
  start();
});

function resizeInput() {
  const input = $('input');
  input.style.height = 'auto';
  input.style.height = Math.min(input.scrollHeight, 160) + 'px';
  updateSend();
}

$('input').addEventListener('input', resizeInput);
$('input').addEventListener('keydown', (event) => {
  if (event.key === 'Enter' && !event.shiftKey && !event.isComposing) {
    event.preventDefault();
    $('composer').requestSubmit();
  }
});
$('stop').addEventListener('click', () => {
  if (current && current.id) ask('stop', String(current.id));
});
$('newChat').addEventListener('click', newChat);
$('close').addEventListener('click', () => ask('close'));
$('model').addEventListener('click', () => ask('settings'));
$('chooseModel').addEventListener('click', () => ask('settings'));
$('summarize').addEventListener('click', () => ask('summarize'));
document.addEventListener('keydown', (event) => {
  if (event.key === 'Escape' && current && current.id) ask('stop', String(current.id));
  if (event.ctrlKey && event.shiftKey && (event.key === 'A' || event.key === 'a')) {
    event.preventDefault();
    ask('close');
  }
});

render();
setBusy(false);
ask('ready');
