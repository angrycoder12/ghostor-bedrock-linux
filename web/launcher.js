'use strict';
const el = id => document.getElementById(id);
const actions = document.querySelectorAll('[data-action]');
for (const button of actions) {
  button.addEventListener('click', () => {
    if (!button.disabled) window.webkit.messageHandlers.ghostor.postMessage(button.dataset.action);
  });
}
function expand(button, open) {
  el(button.getAttribute('aria-controls')).hidden = !open;
  button.setAttribute('aria-expanded', String(open));
}
for (const button of [el('help'), el('toggle')])
  button.addEventListener('click', () => expand(button, button.getAttribute('aria-expanded') !== 'true'));
let previous = '';
window.render = ({snapshot, action, details, installed, enabled, outcome}) => {
  const {state, version, features} = snapshot;
  let title = snapshot.title || 'Checking Minecraft…';
  let detail = snapshot.detail || 'Looking for your BedrockOnLinux installation.';
  let label = state === 'loaded' ? 'Already loaded' : 'Inject client';
  let indicator = state;
  if (action) {
    title = {inject:'Loading Ghostor…', install:'Installing Ghostor…', uninstall:'Removing Ghostor…'}[action];
    detail = 'Keep this window open until the operation finishes.';
    label = 'Working…';
    indicator = 'busy';
  } else if (outcome !== null) {
    title = outcome ? 'Client injected' : 'Restart Minecraft before retrying';
    detail = outcome ? 'Enter a world to use the arrow-key HUD.' : 'The last attempt failed. Check the injector output below.';
    label = outcome ? 'Injected' : 'Restart required';
    indicator = outcome ? 'loaded' : 'error';
    if (!outcome && previous !== 'error') expand(el('toggle'), true);
  }
  previous = indicator;
  el('session').dataset.state = indicator || 'checking';
  for (const button of actions) button.disabled = Boolean(action);
  el('title').textContent = title;
  el('detail').textContent = detail;
  el('label').textContent = label;
  el('version').textContent = version && version !== '—' ? 'v' + version : '';
  el('features').textContent = features || '';
  el('inject').disabled = !enabled;
  el('setup').textContent = installed ? 'Uninstall…' : 'Install to application menu';
  const output = details || JSON.stringify(snapshot,null,2);
  if (el('details').textContent !== output) el('details').textContent = output;
  return true;
};
