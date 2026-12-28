'use strict';
const byId = id => document.getElementById(id);
const node = (name, text, style = '') => {
  const el = document.createElement(name);
  el.textContent = text;
  el.className = style;
  return el;
};
function arrange() {
  const panel = byId('panel'), active = byId('active');
  const narrow = innerWidth < 440;
  const armorSpace = byId('armor').childElementCount ? 88 : 0;
  document.body.classList.toggle('stack', narrow ||
    (active.dataset.left === 'true' && panel.offsetHeight + active.scrollHeight + 38 + armorSpace < innerHeight));
  const rows = byId('rows');
  if (rows.scrollHeight <= rows.clientHeight) {
    rows.scrollTop = 0;
    return;
  }
  // On short screens move only enough to reveal the selected row. In
  // particular, moving up must not recenter the list on every key press.
  const selected = rows.querySelector('.current');
  if (!selected) return;
  const top = selected.offsetTop;
  // Reveal the newly opened group, keeping its parent selectable.
  let end = selected;
  if (selected.classList.contains('open')) {
    while (end.nextElementSibling?.classList.contains('setting')) end = end.nextElementSibling;
  }
  const bottom = end.offsetTop + end.offsetHeight;
  if (bottom > rows.scrollTop + rows.clientHeight)
    rows.scrollTop = Math.min(top, bottom - rows.clientHeight);
  else if (top < rows.scrollTop) rows.scrollTop = top;
}
let lastMenu = '', lastStatus = '', lastList = '', lastArmor = '';
let entries = [];

function paintList() {
  const list = byId('active');
  const items = entries.map(entry => {
    const [name, key] = Array.isArray(entry) ? entry : [entry, ''];
    const row = node('div', name, key ? 'bound' : '');
    if (key) row.append(node('kbd', key));
    return row;
  });
  list.replaceChildren(...items);
  // Include the box in the visible width. Read once after laying out all
  // rows so single letters and localized key names sort consistently.
  const measured = items.map(row => [row, row.getBoundingClientRect().width]);
  measured.sort(([a, aw], [b, bw]) => bw - aw || a.textContent.localeCompare(b.textContent));
  for (const [i, [row]] of measured.entries()) row.style.order = String(i);
}

// Both renderers consume the same 16x16 RGBA pixels, including dye and glint.
const rgb = color => '#' + color.toString(16).padStart(6, '0');
function paintArmor(pieces) {
  const target = byId('armor');
  target.replaceChildren(...pieces.map(([percent, bar, color, material, glint, rgba]) => {
    const part = node('div', '', glint ? 'piece enchanted' : 'piece');
    part.append(node('span', material, 'material'));
    const sprite = document.createElement('canvas');
    sprite.width = sprite.height = 16;
    const ctx = sprite.getContext('2d');
    const image = ctx.createImageData(16, 16);
    if (typeof rgba === 'string' && rgba.length === image.data.length * 2) {
      for (let i = 0; i < image.data.length; i++)
        image.data[i] = Number.parseInt(rgba.slice(i * 2, i * 2 + 2), 16);
      ctx.putImageData(image, 0, 0);
    }
    part.append(sprite);
    const amount = node('span', bar ? '' : percent + '%', bar ? 'track' : 'percent');
    amount.style.color = rgb(color);
    if (bar) {
      const fill = node('i', '');
      fill.style.width = percent + '%';
      amount.setAttribute('aria-label', percent + '%');
      amount.append(fill);
    }
    part.append(amount);
    return part;
  }));
  document.body.classList.toggle('equipped', pieces.length > 0);
}

// Give GTK the same bounds, radius and color as the standalone preview.
function hudBounds() {
  const panel = byId('panel');
  const rect = el => {
    const b = el.getBoundingClientRect();
    return [Math.floor(b.left), Math.floor(b.top), Math.ceil(b.right), Math.ceil(b.bottom)];
  };
  const style = getComputedStyle(panel);
  const radius = parseFloat(style.borderTopLeftRadius);
  const regions = Array.from(byId('active').children, rect);
  const armor = byId('armor');
  if (armor.childElementCount) regions.push(rect(armor));
  return JSON.stringify([innerWidth, innerHeight, radius, rect(panel), regions,
    style.getPropertyValue('--panel').trim()]);
}

window.render = data => {
  const list = byId('active');
  if (!data) {
    // Heartbeats can also restore the list after the surface is remapped.
    if (list.childElementCount !== entries.length) {
      paintList();
      arrange();
    }
    return hudBounds();
  }
  const {title, selected, rows, status, left, active, nativeBackground, armor = []} = data;
  const armorKey = JSON.stringify(armor);
  const gearChanged = lastArmor !== armorKey;
  lastArmor = armorKey;
  byId('panel').classList.toggle('native-background', Boolean(nativeBackground));
  // A shortcut can invalidate the transparent backing store even when
  // the currently displayed menu and selection did not change.
  const listKey = JSON.stringify([active, left]);
  const changed = data.refresh || listKey !== lastList;
  const key = JSON.stringify([title, selected, rows, data.revision]);
  const menu = byId('rows');
  const navigated = gearChanged || changed || key !== lastMenu || menu.childElementCount !== rows.length;
  if (navigated) {
    // WebKit can clear the whole transparent panel while only repainting
    // changed rows. Submit every row and its selection state in one update.
    const keepScroll = byId('title').textContent === title ? menu.scrollTop : 0;
    byId('title').textContent = title;
    // Count modules, so selecting a child doesn't change the denominator.
    const parents = rows.filter(row => !row[2]).length;
    const current = rows.slice(0, selected+1).filter(row => !row[2]).length;
    byId('position').textContent = current + ' / ' + parents;
    menu.replaceChildren(...rows.map(([label, value, setting, disclosure], index) => {
      const row = node('div', '', 'row');
      if (disclosure) {
        row.classList.add('module');
        row.classList.toggle('open', disclosure === 2);
        row.setAttribute('aria-expanded', String(disclosure === 2));
      }
      if (setting && !rows[index+1]?.[2]) row.classList.add('last-setting');
      row.classList.toggle('current', index === selected);
      row.classList.toggle('setting', Boolean(setting));
      row.classList.toggle('on', value === 'ON');
      row.classList.toggle('off', value === 'OFF');
      row.classList.toggle('na', value === 'N/A');
      row.append(node('span', label, 'label'), node('span', value, 'value'));
      return row;
    }));
    menu.scrollTop = keepScroll;
    lastMenu = key;
  }
  const statusKey = JSON.stringify(status);
  if (navigated || statusKey !== lastStatus) {
    byId('status').replaceChildren(...status.map(text => node('div', text, text === 'Crit  Hit now' ? 'ready' : '')));
    lastStatus = statusKey;
  }
  if (changed) {
    entries = active;
    list.dataset.left = String(left);
    lastList = listKey;
  }
  // A selection change can invalidate the transparent backing surface even
  // if the enabled modules are identical. Include the list in the same paint.
  if (navigated || list.childElementCount !== entries.length) paintList();
  if (navigated || byId('armor').childElementCount !== armor.length) paintArmor(armor);
  arrange();
  return hudBounds();
};
window.addEventListener('resize', arrange);
