// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// prism://settings. Reads and changes settings through Prism: window.prompt()
// with a "prism:" command, which Prism answers for this page only.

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

// The accent follows the theme (Ocean on dark, Amber on light, like the
// logo) unless the user picks their own colour.
const ACCENTS = [
  ['theme', 'Match the theme: Ocean on dark, Amber on light'],
];

const COOKIE_HELP = {
  standard: 'Blocks cookies from sites you haven’t visited directly. Sites you use (like a login provider) can still work when embedded elsewhere.',
  strict: 'Blocks every cookie from other sites. Most private, but some sign-ins and embedded content may break.',
};

let current = null;

function setSetting(key, value) {
  const updated = ask('set', key + '\n' + value);
  if (!updated || updated.error) return false;
  render(updated);
  return true;
}

// ---- Rendering --------------------------------------------------------------

function renderSegmented(id, value) {
  for (const button of $(id).querySelectorAll('button'))
    button.setAttribute('aria-checked', button.dataset.value === value ? 'true' : 'false');
}

function render(settings) {
  current = settings;
  document.documentElement.dataset.theme = settings.effectiveTheme === 'light' ? 'light' : 'dark';
  window.prismApplyAccent(settings.accent);

  const select = $('searchEngine');
  if (!select.options.length) {
    for (const engine of settings.searchEngines)
      select.add(new Option(engine.name, engine.id));
    select.add(new Option('Custom…', 'custom'));
  }
  select.value = settings.searchEngine;
  $('customSearchRow').hidden = settings.searchEngine !== 'custom';
  if (document.activeElement !== $('searchURL'))
    $('searchURL').value = settings.searchURL || '';

  renderSegmented('startup', settings.startup);
  $('downloadDir').textContent = settings.downloadDir;

  renderSegmented('theme', settings.theme);
  const accent = (settings.customAccent || '').toLowerCase();
  const preset = !accent;
  for (const button of $('accent').querySelectorAll('button[data-value]'))
    button.setAttribute('aria-checked', preset ? 'true' : 'false');
  const custom = $('accentCustom');
  custom.setAttribute('aria-checked', preset ? 'false' : 'true');
  custom.classList.toggle('chosen', !preset);
  custom.style.setProperty('--custom', preset ? 'transparent' : accent);
  custom.title = preset ? 'Pick your own colour' : 'Your colour (' + accent + '), click to change';
  renderSegmented('tabStyle', settings.tabStyle);

  renderSegmented('cookiePolicy', settings.cookiePolicy);
  $('cookieHelp').textContent = COOKIE_HELP[settings.cookiePolicy] || '';
  $('clearOnExit').checked = !!settings.clearOnExit;
  $('saveHistory').checked = !!settings.saveHistory;
  $('bookmarksBar').checked = !!settings.bookmarksBar;
  renderSegmented('locationDefault', settings.locationDefault);
  renderSegmented('palette', settings.palette);
  renderSegmented('httpsMode', settings.httpsMode);
  $('httpsHelp').textContent = {
    off: 'Sites open the way their address says, http:// or https://.',
    first: 'http:// addresses open with the secure https:// version. Sites without one open unsecured, with a message.',
    only: 'http:// addresses open with https://. If a site has no secure version, Prism asks before opening the unsecured one.',
  }[settings.httpsMode] || '';
  $('stripTrackingParams').checked = !!settings.stripTrackingParams;
  $('fingerprinting').checked = !!settings.fingerprinting;
  $('extensionsInPrivate').checked = !!settings.extensionsInPrivate;
  $('compatibleDrawing').checked = !!settings.compatibleDrawing;
  $('videoQualityLimit').value = settings.videoQualityLimit || '1080';
  $('videoDecoder').value = settings.videoDecoder || 'd3d11';
  $('videoCompositor').checked = settings.videoCompositor !== false;
  $('smoothScrolling').checked = settings.smoothScrolling !== false;
  renderSegmented('tabLayout', settings.tabLayout);
  renderSegmented('groupStyle', settings.groupStyle);
  renderSegmented('newTabShortcuts', settings.newTabShortcuts);
  $('homeButton').checked = !!settings.homeButton;
  document.documentElement.dataset.palette = settings.palette || 'default';
  $('groupStyleHelp').textContent = settings.tabLayout === 'vertical'
    ? 'With tabs on the left side, groups are shown as folders in the list.'
    : settings.groupStyle === 'vivaldi'
      ? 'Two rows: your groups on top, the selected group\'s tabs below.'
      : 'One row: each group is a colored label followed by its tabs.';
  renderSegmented('notificationsDefault', settings.notificationsDefault);
}

// ---- Site permissions ---------------------------------------------------------

const PERMISSION_NAMES = { location: 'Location', notifications: 'Notifications' };

function renderPermissions() {
  const list = $('permissionSites');
  const sites = ask('permissions.list') || [];
  list.textContent = '';
  let count = 0;
  for (const site of sites) {
    for (const kind of ['location', 'notifications']) {
      if (site[kind] === null || site[kind] === undefined) continue;
      count++;
      const row = document.createElement('li');
      const name = document.createElement('span');
      name.textContent = site.name + ' · ' + PERMISSION_NAMES[kind] + ': ' + (site[kind] ? 'allowed' : 'blocked');
      const remove = document.createElement('button');
      remove.textContent = 'Remove';
      remove.addEventListener('click', () => {
        ask('permissions.remove', site.origin + '\n' + kind);
        renderPermissions();
      });
      row.append(name, remove);
      list.appendChild(row);
    }
  }
  if (!count) {
    const none = document.createElement('li');
    none.className = 'none';
    none.textContent = 'No sites have asked yet.';
    list.appendChild(none);
  }
}

// ---- Controls ---------------------------------------------------------------

for (const [color, name] of ACCENTS) {
  const button = document.createElement('button');
  button.dataset.value = color;
  button.className = 'theme-swatch';
  button.title = name;
  button.setAttribute('role', 'radio');
  button.setAttribute('aria-label', name);
  $('accent').appendChild(button);
}

// ---- Accent colour picker -----------------------------------------------------
// WebKit on Windows has no colour dialog for <input type="color">, so the
// picker is drawn here: a saturation/brightness square, a hue slider and a
// hex field.
(function accentPicker() {
  const custom = document.createElement('button');
  custom.id = 'accentCustom';
  custom.className = 'custom-swatch';
  custom.setAttribute('role', 'radio');
  custom.setAttribute('aria-label', 'Custom colour');
  custom.setAttribute('aria-haspopup', 'dialog');
  $('accent').appendChild(custom);

  const panel = document.createElement('div');
  panel.className = 'color-picker';
  panel.hidden = true;
  panel.setAttribute('role', 'dialog');
  panel.setAttribute('aria-label', 'Pick an accent colour');
  panel.innerHTML = '<div class="sv"><div class="sv-thumb"></div></div>'
    + '<input class="hue" type="range" min="0" max="359" step="1" aria-label="Hue">'
    + '<div class="picker-row"><span class="preview"></span>'
    + '<input class="hex" type="text" maxlength="7" spellcheck="false" aria-label="Hex colour">'
    + '<button class="button apply" type="button">Use</button></div>';
  $('accent').parentElement.appendChild(panel);
  const sv = panel.querySelector('.sv'), thumb = panel.querySelector('.sv-thumb');
  const hue = panel.querySelector('.hue'), hex = panel.querySelector('.hex');
  const preview = panel.querySelector('.preview'), apply = panel.querySelector('.apply');
  let h = 210, s = 0.77, v = 1;

  const toHex = (n) => Math.round(n * 255).toString(16).padStart(2, '0');
  function hsvToHex(hh, ss, vv) {
    const f = (n) => { const k = (n + hh / 60) % 6; return vv - vv * ss * Math.max(0, Math.min(k, 4 - k, 1)); };
    return '#' + toHex(f(5)) + toHex(f(3)) + toHex(f(1));
  }
  function hexToHsv(text) {
    const r = parseInt(text.slice(1, 3), 16) / 255, g = parseInt(text.slice(3, 5), 16) / 255, b = parseInt(text.slice(5, 7), 16) / 255;
    const max = Math.max(r, g, b), d = max - Math.min(r, g, b);
    let hh = 0;
    if (d) hh = max === r ? ((g - b) / d) % 6 : max === g ? (b - r) / d + 2 : (r - g) / d + 4;
    return [(hh * 60 + 360) % 360, max ? d / max : 0, max];
  }
  function draw(fromHex) {
    const color = hsvToHex(h, s, v);
    sv.style.background = 'linear-gradient(to top, #000, transparent), linear-gradient(to right, #fff, hsl(' + h + ', 100%, 50%))';
    thumb.style.left = (s * 100) + '%';
    thumb.style.top = ((1 - v) * 100) + '%';
    thumb.style.background = color;
    hue.value = String(Math.round(h));
    preview.style.background = color;
    if (!fromHex) hex.value = color;
    hex.classList.remove('invalid');
  }
  function open() {
    // Start from the colour in use (the theme's, until one is picked).
    const start = /^#[0-9a-f]{6}$/i.test(current && current.accent || '') ? current.accent : '#3aa0ff';
    [h, s, v] = hexToHsv(start);
    draw();
    panel.hidden = false;
    hex.focus();
    hex.select();
  }
  const close = () => { panel.hidden = true; };
  function use() {
    const color = /^#[0-9a-f]{6}$/i.test(hex.value.trim()) ? hex.value.trim().toLowerCase() : hsvToHex(h, s, v);
    close();
    setSetting('accent', color);
  }

  custom.addEventListener('click', (event) => {
    event.stopPropagation();
    if (panel.hidden) open(); else close();
  });
  const pick = (event) => {
    const box = sv.getBoundingClientRect();
    s = Math.min(1, Math.max(0, (event.clientX - box.left) / box.width));
    v = 1 - Math.min(1, Math.max(0, (event.clientY - box.top) / box.height));
    draw();
  };
  sv.addEventListener('pointerdown', (event) => {
    sv.setPointerCapture(event.pointerId);
    pick(event);
    const move = (e) => pick(e);
    const up = () => { sv.removeEventListener('pointermove', move); sv.removeEventListener('pointerup', up); };
    sv.addEventListener('pointermove', move);
    sv.addEventListener('pointerup', up);
  });
  hue.addEventListener('input', () => { h = Number(hue.value); draw(); });
  hex.addEventListener('input', () => {
    let text = hex.value.trim();
    if (text && text[0] !== '#') text = '#' + text;
    if (/^#[0-9a-f]{6}$/i.test(text)) {
      [h, s, v] = hexToHsv(text);
      draw(true);
    } else hex.classList.add('invalid');
  });
  hex.addEventListener('keydown', (event) => {
    if (event.key === 'Enter') use();
    if (event.key === 'Escape') close();
  });
  apply.addEventListener('click', use);
  panel.addEventListener('click', (event) => event.stopPropagation());
  document.addEventListener('click', close);
  document.addEventListener('keydown', (event) => { if (event.key === 'Escape') close(); });
})();

for (const id of ['startup', 'theme', 'accent', 'tabStyle', 'cookiePolicy', 'locationDefault', 'notificationsDefault',
  'palette', 'tabLayout', 'groupStyle', 'newTabShortcuts', 'httpsMode']) {
  $(id).addEventListener('click', (event) => {
    const button = event.target.closest('button');
    if (button) setSetting(id, button.dataset.value);
  });
}

$('searchEngine').addEventListener('change', () => {
  const value = $('searchEngine').value;
  if (value === 'custom') {
    // Only switch once there's a valid custom address.
    $('customSearchRow').hidden = false;
    if (current && current.searchURL) setSetting('searchEngine', 'custom');
    else $('searchURL').focus();
  } else {
    setSetting('searchEngine', value);
  }
});

function saveCustomSearch() {
  const value = $('searchURL').value.trim();
  const valid = /^https?:\/\/.+/i.test(value) && value.includes('%s');
  $('searchURLError').hidden = valid || !value;
  if (valid) setSetting('searchURL', value);
}
$('searchURL').addEventListener('change', saveCustomSearch);
$('searchURL').addEventListener('keydown', (event) => {
  if (event.key === 'Enter') saveCustomSearch();
});

$('changeDownloads').addEventListener('click', () => {
  const updated = ask('pickDownloadFolder');
  if (updated && !updated.error) render(updated);
});
$('openDownloads').addEventListener('click', () => ask('openDownloads'));

$('stripTrackingParams').addEventListener('change', () => {
  setSetting('stripTrackingParams', $('stripTrackingParams').checked ? '1' : '0');
});
$('fingerprinting').addEventListener('change', () => {
  setSetting('fingerprinting', $('fingerprinting').checked ? '1' : '0');
});
$('compatibleDrawing').addEventListener('change', () => {
  setSetting('compatibleDrawing', $('compatibleDrawing').checked ? '1' : '0');
});
$('smoothScrolling').addEventListener('change', () => {
  setSetting('smoothScrolling', $('smoothScrolling').checked ? '1' : '0');
});
$('videoCompositor').addEventListener('change', () => {
  setSetting('videoCompositor', $('videoCompositor').checked ? '1' : '0');
});
$('videoDecoder').addEventListener('change', () => {
  setSetting('videoDecoder', $('videoDecoder').value);
});
$('videoQualityLimit').addEventListener('change', () => {
  setSetting('videoQualityLimit', $('videoQualityLimit').value);
});
$('extensionsInPrivate').addEventListener('change', () => {
  setSetting('extensionsInPrivate', $('extensionsInPrivate').checked ? '1' : '0');
});

const PRIVACY_NAMES = { https: 'HTTPS', params: 'Remove tracking', fingerprinting: 'Fingerprinting protection' };
function renderPrivacySites() {
  const list = $('privacySites');
  const sites = ask('privacy.list') || [];
  list.textContent = '';
  for (const site of sites) {
    const parts = Object.keys(PRIVACY_NAMES).filter((key) => site[key] !== null && site[key] !== undefined)
      .map((key) => PRIVACY_NAMES[key] + ' ' + (site[key] ? 'on' : 'off'));
    const row = document.createElement('li');
    const name = document.createElement('span');
    name.textContent = site.site + ' · ' + parts.join(', ');
    const remove = document.createElement('button');
    remove.textContent = 'Remove';
    remove.addEventListener('click', () => {
      ask('privacy.remove', site.site);
      renderPrivacySites();
    });
    row.append(name, remove);
    list.appendChild(row);
  }
  if (!sites.length) {
    const none = document.createElement('li');
    none.className = 'none';
    none.textContent = 'None.';
    list.appendChild(none);
  }
}

$('homeButton').addEventListener('change', () => {
  setSetting('homeButton', $('homeButton').checked ? '1' : '0');
});

// ---- New tab background ----------------------------------------------------------

function renderBackground() {
  const set = ask('newTabBackground') === 'set';
  $('backgroundStatus').textContent = set ? 'A picture of yours (a copy is kept in Prism\'s folder).' : 'None.';
  $('clearBackground').hidden = !set;
}
$('pickBackground').addEventListener('click', () => {
  ask('pickNewTabBackground');
  renderBackground();
});
$('clearBackground').addEventListener('click', () => {
  ask('clearNewTabBackground');
  renderBackground();
});

// ---- Custom CSS --------------------------------------------------------------------

function flash(id, text) {
  $(id).textContent = text;
  setTimeout(() => { $(id).textContent = ''; }, 4000);
}

function addSiteRuleEditor(rule) {
  const box = document.createElement('div');
  box.className = 'site-rule';
  const head = document.createElement('div');
  head.className = 'head';
  const sites = document.createElement('textarea');
  sites.className = 'sites';
  sites.rows = 1;
  sites.spellcheck = false;
  sites.placeholder = 'example.com';
  sites.value = rule.sites || '';
  sites.setAttribute('aria-label', 'Sites');
  const enabled = document.createElement('label');
  enabled.className = 'switch';
  enabled.title = 'On or off';
  enabled.innerHTML = '<input type="checkbox"><span></span>';
  enabled.querySelector('input').checked = rule.enabled !== false;
  const remove = document.createElement('button');
  remove.className = 'button secondary remove';
  remove.textContent = 'Remove';
  remove.addEventListener('click', () => box.remove());
  head.append(sites, enabled, remove);
  const css = document.createElement('textarea');
  css.className = 'css';
  css.rows = 5;
  css.spellcheck = false;
  css.placeholder = 'body { font-size: 18px !important; }';
  css.value = rule.css || '';
  css.setAttribute('aria-label', 'CSS');
  box.append(head, css);
  $('siteRules').appendChild(box);
}

function renderUserCSS() {
  const data = ask('usercss.get') || { interface: '', sites: [] };
  $('interfaceCSS').value = data.interface || '';
  $('siteRules').textContent = '';
  for (const rule of data.sites || []) addSiteRuleEditor(rule);
}

$('interfaceCSSSave').addEventListener('click', () => {
  flash('interfaceCSSStatus', ask('usercss.setInterface', $('interfaceCSS').value) ? 'Saved.' : 'Couldn\'t save (too long?).');
});
$('addSiteRule').addEventListener('click', () => addSiteRuleEditor({ sites: '', css: '', enabled: true }));
$('siteRulesSave').addEventListener('click', () => {
  const rules = [...document.querySelectorAll('.site-rule')].map((box) => ({
    sites: box.querySelector('.sites').value,
    css: box.querySelector('.css').value,
    enabled: box.querySelector('.switch input').checked,
  })).filter((rule) => rule.sites.trim() || rule.css.trim());
  flash('siteRulesStatus', ask('usercss.setSites', JSON.stringify(rules)) ? 'Saved. Reload open pages to see the change.' : 'Couldn\'t save.');
});

$('saveHistory').addEventListener('change', () => {
  setSetting('saveHistory', $('saveHistory').checked ? '1' : '0');
});
$('bookmarksBar').addEventListener('change', () => {
  setSetting('bookmarksBar', $('bookmarksBar').checked ? '1' : '0');
});

$('clearOnExit').addEventListener('change', () => {
  setSetting('clearOnExit', $('clearOnExit').checked ? '1' : '0');
});

$('clearNow').addEventListener('click', () => {
  const what = [];
  if ($('clearCookies').checked) what.push('cookies');
  if ($('clearCache').checked) what.push('cache');
  if ($('clearHistory').checked) what.push('history');
  if (!what.length) {
    $('clearStatus').textContent = 'Pick what to clear first.';
    return;
  }
  const started = ask('clearData', what.join(','));
  $('clearStatus').textContent = started ? 'Clearing… you’ll see a message when it’s done.' : 'Couldn’t clear data.';
});

$('openData').addEventListener('click', () => ask('openDataFolder'));

// Highlight the section you're looking at in the sidebar.
const links = [...document.querySelectorAll('#sidebar a')];
function updateCurrentSection() {
  let currentId = 'general';
  for (const section of document.querySelectorAll('section')) {
    if (section.getBoundingClientRect().top < 120) currentId = section.id;
  }
  // At the bottom of the page, the last section counts as current.
  if (window.innerHeight + window.scrollY >= document.body.scrollHeight - 4)
    currentId = document.querySelectorAll('section')[document.querySelectorAll('section').length - 1].id;
  for (const link of links)
    link.classList.toggle('current', link.getAttribute('href') === '#' + currentId);
}
window.addEventListener('scroll', updateCurrentSection, { passive: true });


// ---- Shields ---------------------------------------------------------------------

const LIST_GROUPS = [
  ['ads', 'Ads'],
  ['privacy', 'Privacy'],
  ['malware', 'Malware protection'],
  ['fixes', 'Fixes for broken sites'],
  ['annoyances', 'Annoyances (cookie notices, popups, social widgets)'],
];

let shieldsCustomDirty = false;

function formatSize(bytes) {
  if (!bytes) return 'not downloaded';
  return bytes >= 1024 * 1024 ? (bytes / (1024 * 1024)).toFixed(1) + ' MB' : Math.round(bytes / 1024) + ' KB';
}

function shieldsStatusText(state) {
  if (!state.available) return state.message || 'Prism Shields isn’t available in this copy of Prism.';
  if (!state.enabled) return 'Off. Ads and trackers aren’t blocked.';
  if (state.status === 'downloading' || state.status === 'building' || state.status === 'starting')
    return state.message || 'Getting filter lists ready…';
  if (state.status === 'error') return state.message;
  return 'On. ' + (state.message ? state.message : 'Blocking ads and trackers on every site.');
}

function fillEntries(list, items, emptyText, command) {
  list.textContent = '';
  if (!items.length) {
    const none = document.createElement('li');
    none.className = 'none';
    none.textContent = emptyText;
    list.appendChild(none);
    return;
  }
  for (const item of items) {
    const row = document.createElement('li');
    const name = document.createElement('span');
    name.textContent = item;
    const remove = document.createElement('button');
    remove.textContent = 'Remove';
    remove.addEventListener('click', () => renderShields(ask(command, item)));
    row.append(name, remove);
    list.appendChild(row);
  }
}

function renderShields(state) {
  if (!state) return;
  $('shieldsEnabled').checked = !!state.enabled;
  $('shieldsEnabled').disabled = !state.available;
  $('shieldsStatus').textContent = shieldsStatusText(state);

  const lists = $('shieldsLists');
  lists.textContent = '';
  for (const [group, title] of LIST_GROUPS) {
    const inGroup = (state.lists || []).filter((list) => list.group === group);
    if (!inGroup.length) continue;
    const heading = document.createElement('h3');
    heading.textContent = title;
    lists.appendChild(heading);
    for (const list of inGroup) {
      const label = document.createElement('label');
      const box = document.createElement('input');
      box.type = 'checkbox';
      box.checked = list.on;
      box.disabled = !state.available;
      box.addEventListener('change', () => renderShields(ask('shields.setList', list.id + '\n' + (box.checked ? '1' : '0'))));
      const name = document.createElement('span');
      name.textContent = list.name;
      const size = document.createElement('span');
      size.className = 'size';
      size.textContent = list.on ? formatSize(list.size) : '';
      label.append(box, name, size);
      lists.appendChild(label);
    }
  }

  $('shieldsUpdated').textContent = state.updated
    ? 'Last checked ' + new Date(state.updated * 1000).toLocaleString() + '.'
    : '';
  const busy = state.status === 'downloading' || state.status === 'building' || state.status === 'starting';
  $('shieldsUpdate').disabled = busy || !state.available || !state.enabled;
  $('shieldsUpdate').textContent = busy ? 'Updating…' : 'Update now';
  $('shieldsStats').textContent = state.domains
    ? state.domains.toLocaleString() + ' ad and tracker domains · ' + (state.blocked || 0).toLocaleString() + ' blocked since Prism started'
    : '';

  if (!shieldsCustomDirty) $('shieldsCustom').value = state.custom || '';
  fillEntries($('shieldsSites'), state.disabledSites || [], 'None. Shields is on everywhere.', 'shields.removeDisabledSite');
  fillEntries($('shieldsAllowed'), state.allowedDomains || [], 'None.', 'shields.removeAllowedDomain');
}

$('shieldsEnabled').addEventListener('change', () => renderShields(ask('shields.setEnabled', $('shieldsEnabled').checked ? '1' : '0')));
$('shieldsUpdate').addEventListener('click', () => renderShields(ask('shields.update')));
$('shieldsCustom').addEventListener('input', () => {
  shieldsCustomDirty = true;
  $('shieldsCustomStatus').textContent = '';
});
$('shieldsCustomSave').addEventListener('click', () => {
  shieldsCustomDirty = false;
  renderShields(ask('shields.setCustom', $('shieldsCustom').value));
  $('shieldsCustomStatus').textContent = 'Saved. Applies to pages you load from now on.';
});

// Live updates from Prism (download progress, finished updates).
window.prismShieldsEvent = function (event) {
  if (event && event.type === 'shields' && event.state) renderShields(event.state);
};

// prism://settings#shields (from the Shields panel and elsewhere).
window.prismShowSection = function (id) {
  const section = document.getElementById(id);
  if (section) section.scrollIntoView({ block: 'start' });
};

// ---- Start ------------------------------------------------------------------

const version = ask('version');
$('version').textContent = version ? version : '';

const initial = ask('get');
if (initial) {
  render(initial);
} else {
  document.body.insertAdjacentHTML('afterbegin', '<p class="card" style="margin:16px">Open this page in Prism to change settings.</p>');
}
renderShields(ask('shields.get'));
renderPermissions();
renderUserCSS();
renderBackground();
renderPrivacySites();

// Prism calls this when a setting changes elsewhere (Ctrl+Shift+B, the menu).
window.prismSettingsChanged = () => {
  const settings = ask('get');
  if (settings) render(settings);
  renderPermissions();
  renderPrivacySites();
};
const startSection = new URLSearchParams(location.search).get('section');
if (startSection) requestAnimationFrame(() => window.prismShowSection(startSection));
updateCurrentSection();

// ---- About › Performance ------------------------------------------------------------
function showPerformance(data) {
  if (!data) return;
  const parts = [];
  parts.push(data.stalls ? data.stalls + ' time' + (data.stalls === 1 ? '' : 's') + ' Prism was busy for a quarter second or more (longest ' + data.longest + ' ms).' : 'Prism hasn\u2019t been noticeably busy.');
  for (const ext of data.extensions || [])
    parts.push(ext.name + ' made ' + ext.slow + ' request' + (ext.slow === 1 ? '' : 's') + ' wait (longest ' + ext.worst + ' ms' + (ext.timedOut ? ', ' + ext.timedOut + ' without an answer' : '') + ').');
  $('perfSummary').textContent = parts.join(' ');
  $('perfLog').textContent = (data.lines || []).join('\n') || 'Nothing noted yet.';
  $('perfLog').scrollTop = $('perfLog').scrollHeight;
}
$('perfRefresh').addEventListener('click', () => showPerformance(ask('perf.log')));
$('perfClear').addEventListener('click', () => showPerformance(ask('perf.clear')));
$('perfCopy').addEventListener('click', () => {
  const area = document.createElement('textarea');
  area.value = $('perfSummary').textContent + '\n\n' + $('perfLog').textContent;
  document.body.appendChild(area);
  area.select();
  document.execCommand('copy');
  area.remove();
  $('perfCopy').textContent = 'Copied';
  setTimeout(() => { $('perfCopy').textContent = 'Copy'; }, 1500);
});
showPerformance(ask('perf.log'));

// ---- Reading views (ACI) --------------------------------------------------------------
const ACI_VIEWS = { focus: 'Focus', dyslexia: 'Dyslexia-friendly', dense: 'Dense' };
function showAci(data) {
  if (!data) return;
  $('aciDefault').value = data.default || 'off';
  const font = (data.settings && data.settings.font) || 'comic';
  $('aciFont').value = font.startsWith('system:') ? 'system' : font;
  $('aciSystemRow').hidden = !font.startsWith('system:') && $('aciFont').value !== 'system';
  $('aciSystemFont').value = font.startsWith('system:') ? font.slice(7) : $('aciSystemFont').value;
  $('aciFileRow').hidden = font !== 'file';
  $('aciFileName').textContent = data.settings && data.settings.fileName ? 'Using ' + data.settings.fileName + '.' : 'A .ttf, .otf, .woff or .woff2 file. Prism keeps its own copy.';
  $('aciBionic').checked = !!(data.settings && data.settings.bionic);
  const box = $('aciSites');
  box.textContent = '';
  for (const entry of data.sites || []) {
    const row = document.createElement('div');
    row.className = 'row';
    const label = document.createElement('div');
    label.className = 'label';
    const title = document.createElement('span');
    title.className = 'title';
    title.textContent = entry.site;
    const view = document.createElement('p');
    view.className = 'dim';
    view.textContent = ACI_VIEWS[entry.view] || entry.view;
    label.append(title, view);
    const remove = document.createElement('button');
    remove.className = 'button secondary';
    remove.textContent = 'Remove';
    remove.addEventListener('click', () => showAci(ask('aci.removeSite', entry.site)));
    row.append(label, remove);
    box.appendChild(row);
  }
  if (!(data.sites || []).length) box.innerHTML = '<p class="dim">None yet.</p>';
}
$('aciDefault').addEventListener('change', () => showAci(ask('aci.set', 'default\n' + $('aciDefault').value)));
$('aciFont').addEventListener('change', () => {
  const value = $('aciFont').value;
  if (value === 'system') {
    $('aciSystemRow').hidden = false;
    $('aciFileRow').hidden = true;
    if (!$('aciFontList').children.length)
      for (const name of ask('aci.systemFonts') || []) $('aciFontList').appendChild(new Option(name));
    $('aciSystemFont').focus();
    return;
  }
  if (value === 'file') {
    $('aciSystemRow').hidden = true;
    $('aciFileRow').hidden = false;
    showAci(ask('aci.fontFile'));
    return;
  }
  showAci(ask('aci.set', 'font\n' + JSON.stringify(value)));
});
$('aciSystemFont').addEventListener('change', () => {
  const name = $('aciSystemFont').value.trim();
  if (name) showAci(ask('aci.set', 'font\n' + JSON.stringify('system:' + name)));
});
$('aciPickFile').addEventListener('click', () => showAci(ask('aci.fontFile')));
$('aciBionic').addEventListener('change', () => showAci(ask('aci.set', 'bionic\n' + ($('aciBionic').checked ? 'true' : 'false'))));
showAci(ask('aci.get'));

// ---- Translation ----------------------------------------------------------------------
function megabytes(bytes) {
  return bytes >= 1e9 ? (bytes / 1e9).toFixed(1) + ' GB' : Math.max(1, Math.round(bytes / 1e6)) + ' MB';
}
let translateTimer = 0;
function translateRow(titleText, detailText, buttonText, onClick) {
  const row = document.createElement('div');
  row.className = 'row';
  const label = document.createElement('div');
  label.className = 'label';
  const title = document.createElement('span');
  title.className = 'title';
  title.textContent = titleText;
  label.appendChild(title);
  if (detailText) {
    const detail = document.createElement('p');
    detail.className = 'dim';
    detail.textContent = detailText;
    label.appendChild(detail);
  }
  row.appendChild(label);
  if (buttonText) {
    const button = document.createElement('button');
    button.className = 'button secondary';
    button.textContent = buttonText;
    button.addEventListener('click', onClick);
    row.appendChild(button);
  }
  return row;
}
function showTranslate(data) {
  if (!data) return;
  $('translateUnavailable').hidden = data.available !== false;
  $('translateMode').value = data.mode || 'auto';
  const select = $('translateTo');
  const targets = data.targets && data.targets.length ? data.targets : [{ code: data.to, name: data.toName }];
  const key = targets.map((t) => t.code).join(',');
  if (select.dataset.key !== key) {
    select.textContent = '';
    for (const target of targets) select.appendChild(new Option(target.name, target.code));
    select.dataset.key = key;
  }
  select.value = data.to;
  // The right-click menu's languages: a box per language Prism can
  // translate into.
  const chosen = new Set(data.menuLanguages || [data.to]);
  const box = $('translateMenuLanguages');
  box.textContent = '';
  for (const target of targets) {
    const label = document.createElement('label');
    const input = document.createElement('input');
    input.type = 'checkbox';
    input.value = target.code;
    input.checked = chosen.has(target.code) || target.code === data.to;
    input.disabled = target.code === data.to;
    input.addEventListener('change', () => {
      const codes = [...box.querySelectorAll('input:checked')].map((i) => i.value).filter((c) => c !== data.to);
      showTranslate(ask('translate.set', 'menuLanguages\n' + codes.join(',')));
    });
    label.appendChild(input);
    label.appendChild(document.createTextNode(' ' + target.name));
    box.appendChild(label);
  }
  const catalog = $('translateCatalog');
  if (data.catalog === 'loading') catalog.textContent = 'Getting the list of languages from Mozilla…';
  else if (data.catalog === 'error') catalog.textContent = 'Couldn’t get the list of languages: ' + (data.error || 'no connection') + '.';
  else catalog.textContent = '';

  const downloading = data.downloading;
  const progress = $('translateProgress');
  progress.hidden = !downloading;
  if (downloading) {
    const percent = downloading.total ? Math.round(downloading.received * 100 / downloading.total) : 0;
    progress.textContent = 'Downloading ' + downloading.name + '… ' + percent + '% of ' + megabytes(downloading.total);
  }
  $('translateUsed').textContent = data.used ? 'Using ' + megabytes(data.used) + '. A language translates both ways (to and from English).' : 'None downloaded yet. A language translates both ways (to and from English).';
  const list = $('translateLanguages');
  list.textContent = '';
  for (const language of data.languages || []) {
    list.appendChild(translateRow(language.name, megabytes(language.size) + (language.downloaded ? ', on this PC' : ''),
      language.downloaded ? 'Delete' : 'Download',
      () => showTranslate(ask(language.downloaded ? 'translate.remove' : 'translate.download', language.code))));
  }
  if (!(data.languages || []).length) list.innerHTML = '<p class="dim">The list appears once Prism has it from Mozilla.</p>';

  const never = $('translateNever');
  never.textContent = '';
  for (const language of data.neverLanguages || [])
    never.appendChild(translateRow(language.name, 'Language', 'Remove', () => showTranslate(ask('translate.removeNeverLanguage', language.code))));
  for (const site of data.neverSites || [])
    never.appendChild(translateRow(site, 'Site', 'Remove', () => showTranslate(ask('translate.removeNeverSite', site))));
  if (!never.children.length) never.innerHTML = '<p class="dim">None.</p>';

  const always = $('translateAlways');
  always.textContent = '';
  for (const language of data.alwaysLanguages || [])
    always.appendChild(translateRow(language.name, null, 'Remove', () => showTranslate(ask('translate.removeAlwaysLanguage', language.code))));
  $('translateAlwaysCard').hidden = !(data.alwaysLanguages || []).length;

  // Keep up with downloads and the list arriving.
  clearTimeout(translateTimer);
  if (downloading || data.catalog === 'loading') translateTimer = setTimeout(() => showTranslate(ask('translate.get')), 1000);
}
$('translateMode').addEventListener('change', () => showTranslate(ask('translate.set', 'mode\n' + $('translateMode').value)));
$('translateTo').addEventListener('change', () => showTranslate(ask('translate.set', 'to\n' + $('translateTo').value)));
$('translateRemoveAll').addEventListener('click', () => {
  if (window.confirm('Delete every downloaded language? They download again when needed.')) showTranslate(ask('translate.removeAll'));
});
showTranslate(ask('translate.get'));

// ---- Assistant ----------------------------------------------------------------------
let assistantTimer = 0;
let assistantData = null;
let assistantModels = null;
function gigabytes(bytes) {
  return (bytes / 1e9).toFixed(1) + ' GB';
}
function showAssistantModels(models) {
  if (models) assistantModels = models;
  const data = assistantData;
  if (!data || !assistantModels) return;
  const running = assistantModels.running;
  $('assistantStatus').textContent = running
    ? 'Ollama is running' + (assistantModels.models.length ? ', with ' + assistantModels.models.length + ' model' + (assistantModels.models.length === 1 ? '' : 's') + '.' : ', with no models yet. Download one below.')
    : assistantModels.error + ' Install Ollama from ollama.com/download and start it, then check again.';
  const select = $('assistantModel');
  select.textContent = '';
  const names = assistantModels.models.map((model) => model.name);
  const none = document.createElement('option');
  none.value = '';
  none.textContent = 'Choose a model';
  select.appendChild(none);
  for (const model of assistantModels.models) {
    const option = document.createElement('option');
    option.value = model.name;
    option.textContent = model.name + ' (' + gigabytes(model.size) + ')';
    select.appendChild(option);
  }
  if (data.model && !names.includes(data.model)) {
    const option = document.createElement('option');
    option.value = data.model;
    option.textContent = data.model + (running ? ' (not in Ollama)' : '');
    select.appendChild(option);
  }
  select.value = data.model || '';
  $('assistantModelHelp').textContent = running && !names.length ? 'Download a model first.' : 'One of the models in Ollama.';
  const list = $('assistantSuggestions');
  list.textContent = '';
  const pulling = data.pull && data.pull.active;
  for (const suggestion of data.suggestions || []) {
    const have = names.includes(suggestion.name) || names.includes(suggestion.name + ':latest');
    const isUsed = data.model === suggestion.name;
    const row = translateRow(suggestion.name, suggestion.size + ', for ' + suggestion.fits + '. ' + suggestion.note,
      have ? (isUsed ? null : 'Use') : 'Download', () => {
        if (have) showAssistant(ask('assistant.set', 'model\n' + suggestion.name));
        else showAssistant(ask('assistant.pull', suggestion.name) && ask('assistant.get'));
      });
    const button = row.querySelector('button');
    if (button && !have) button.disabled = !running || pulling;
    if (isUsed) {
      const tag = document.createElement('span');
      tag.className = 'dim';
      tag.textContent = 'In use';
      row.appendChild(tag);
    }
    list.appendChild(row);
  }
}
function showAssistant(data) {
  if (!data) return;
  assistantData = data;
  $('assistantEnabled').checked = !!data.enabled;
  $('assistantChat').checked = !!data.chat;
  $('assistantChat').disabled = !data.enabled;
  $('assistantWebSearch').checked = !!data.webSearch;
  $('assistantWebSearch').disabled = !data.enabled || !data.chat;
  const readable = ['duckduckgo', 'brave', 'startpage', 'bing'].includes(data.searchEngineChosen);
  $('assistantSearchHelp').textContent = 'A globe button in the panel: when it\u2019s on, your question is searched with ' + data.searchEngine
    + ' (Settings \u203a Search) and the top results are read and given to the model, with the sources listed under the answer. Only your question goes to the search engine.'
    + (readable ? '' : ' Prism can\u2019t read the results of the search engine you chose, so it uses DuckDuckGo for this.');
  $('assistantStartOllama').checked = !!data.startOllama;
  $('assistantStartOllama').disabled = !data.enabled;
  const started = {
    1: 'Ollama was already running when Prism started, so Prism leaves it alone.',
    2: 'Prism started Ollama this time and stops it when Prism closes.',
    3: 'Prism couldn’t find Ollama on this computer. Install it from ollama.com/download.',
    4: 'Prism found Ollama but couldn’t start it.',
  }[data.ollamaState];
  $('assistantStartHelp').textContent = 'If Ollama isn’t running when Prism starts, Prism starts it in the background, and stops it again when Prism closes. An Ollama you started yourself is left alone.'
    + (started && data.startOllama ? ' ' + started : '');
  if (document.activeElement !== $('assistantEndpoint')) $('assistantEndpoint').value = data.endpoint;
  const pull = data.pull;
  const progress = $('assistantProgress');
  progress.hidden = !pull;
  if (pull) {
    if (pull.error) progress.textContent = 'Couldn’t download ' + pull.name + ': ' + pull.error;
    else if (!pull.active) progress.textContent = pull.name + ' is downloaded.';
    else if (pull.total) progress.textContent = 'Downloading ' + pull.name + ': ' + Math.floor(pull.completed / pull.total * 100) + '% of ' + gigabytes(pull.total);
    else progress.textContent = 'Downloading ' + pull.name + ': ' + pull.status;
  }
  clearTimeout(assistantTimer);
  if (pull && pull.active) {
    assistantTimer = setTimeout(() => {
      const next = ask('assistant.get');
      // Finished: the new model is in Ollama now (and used if none was chosen).
      if (next && next.pull && !next.pull.active && !next.pull.error) {
        if (!next.model) {
          showAssistant(ask('assistant.set', 'model\n' + next.pull.name));
          showAssistantModels(ask('assistant.models'));
          return;
        }
        showAssistantModels(ask('assistant.models'));
      }
      showAssistant(next);
    }, 1000);
  }
  showAssistantModels();
}
$('assistantEnabled').addEventListener('change', () => showAssistant(ask('assistant.set', 'enabled\n' + ($('assistantEnabled').checked ? '1' : '0'))));
$('assistantWebSearch').addEventListener('change', () => showAssistant(ask('assistant.set', 'webSearch\n' + ($('assistantWebSearch').checked ? '1' : '0'))));
$('assistantStartOllama').addEventListener('change', () => {
  showAssistant(ask('assistant.set', 'startOllama\n' + ($('assistantStartOllama').checked ? '1' : '0')));
  // Starting takes a moment.
  setTimeout(() => { showAssistant(ask('assistant.get')); showAssistantModels(ask('assistant.models')); }, 3000);
});
$('assistantChat').addEventListener('change', () => showAssistant(ask('assistant.set', 'chat\n' + ($('assistantChat').checked ? '1' : '0'))));
$('assistantModel').addEventListener('change', () => showAssistant(ask('assistant.set', 'model\n' + $('assistantModel').value)));
$('assistantEndpoint').addEventListener('change', () => {
  showAssistant(ask('assistant.set', 'endpoint\n' + $('assistantEndpoint').value.trim()));
  showAssistantModels(ask('assistant.models'));
});
$('assistantCheck').addEventListener('click', () => showAssistantModels(ask('assistant.models')));
showAssistant(ask('assistant.get'));
// Ollama answers on its own time; asked once the page is showing.
setTimeout(() => showAssistantModels(ask('assistant.models')), 0);
