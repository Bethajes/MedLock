// MedLock dashboard. No build step and no server: it talks to the box through ntfy.sh.
// Commands go to <channel>. The box answers on <channel>-out; the last line of each answer is its state as JSON.
'use strict';
const HOST = 'https://ntfy.sh/', DEVICE = 'MEDLOCK-01';
const $ = id => document.getElementById(id);
const store = {
  get(k) { try { return localStorage.getItem('ml_' + k); } catch { return null; } },
  set(k, v) { try { localStorage.setItem('ml_' + k, v); } catch { /* private mode: works until closed */ } },
};
const clock = t => new Date(t).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit', second: '2-digit' });
const hex = n => [...crypto.getRandomValues(new Uint8Array(n))].map(b => b.toString(16).padStart(2, '0')).join('');
async function copy(text, out, done) {
  try { await navigator.clipboard.writeText(text); $(out).textContent = done; return true; }
  catch { $(out).textContent = 'Copying was blocked. Press and hold the text to select it.'; return false; }
}

// ---------- pairing ----------
const PAIR = /^([A-Za-z0-9_-]{8,50})\.([A-Za-z0-9_-]{8,64})$/;
let channel, secret;
function setPair(code) {
  const m = PAIR.exec(code || '');
  if (!m) return false;
  [, channel, secret] = m;
  store.set('pair', code);
  $('pair').value = code;
  $('url').textContent = HOST + channel;
  return true;
}
if (!setPair(store.get('pair'))) setPair(`medlock-${hex(6)}.${hex(16)}`);

// ---------- box state ----------
const STATES = [
  ['Active', 'ok', 'The machine has power.'],
  ['Payment warning', 'warn', 'The machine has power. The box shows the days left.'],
  ['Lock pending', 'warn', ''],
  ['Final notice', 'warn', 'Power goes off in a few seconds.'],
  ['Locked', 'bad', 'Power to the machine is off.'],
  ['Restoring', 'warn', 'Power returns after a short rest that protects the machine.'],
  ['Emergency override', 'warn', 'Power is on for emergency use, then the lock is due again.'],
];
const LOADS = ['Scanning', 'On, idle', 'Standby', 'Off', 'Sensor fault'];
let box = null;
function showBox() {
  if (!box) return;
  const [name, tone, hint] = STATES[box.st];
  $('hero').dataset.tone = tone;
  $('state').textContent = name;
  $('hint').textContent = box.offline ? 'The box lost its signal. It will not start a lock while offline.' : box.st !== 2 ? hint
    : box.load === 4 ? 'On hold: the current sensor has a fault.'
    : box.load < 2 ? 'Waiting: the machine is in use or still switched on.' : 'The machine is off or in standby. Quiet period running.';
  $('flow').setAttribute('class', box.open ? 'live cut' : 'live');
  $('rtext').textContent = box.open ? 'Relay open' : 'Relay closed';
  $('load').textContent = box.open ? 'No power' : LOADS[box.load];
  $('relay').textContent = box.open ? 'Open' : 'Closed';
  $('lid').textContent = box.lid ? 'Open' : 'Closed';
  $('days').textContent = box.st === 1 ? box.days : '–';
  ago();
}
function ago() {
  if (!box) return;
  const s = Math.max(0, Math.round((Date.now() - box.at) / 1000));
  $('heard').textContent = 'Last report ' + (s < 10 ? 'just now' : s < 60 ? s + ' seconds ago' : s < 3600 ? Math.floor(s / 60) + ' min ago' : Math.floor(s / 3600) + ' h ago. Press Check box');
}

// ---------- commands ----------
const CMDS = [['LOCK', 'Lock'], ['UNLOCK', 'Unlock'], ['WARN', 'Warn'], ['STATUS', 'Check box']];
let cmd = 'LOCK', num = 0, text = '', used = false;
const lastNum = () => parseInt(store.get('n')) || 0;
const word = () => cmd === 'WARN' ? 'WARN' + Math.min(99, Math.max(1, parseInt($('wd').value) || 7)) : cmd;
async function sign(w, n) {
  const enc = s => new TextEncoder().encode(s);
  const key = await crypto.subtle.importKey('raw', enc(secret), { name: 'HMAC', hash: 'SHA-256' }, false, ['sign']);
  const mac = new DataView(await crypto.subtle.sign('HMAC', key, enc(`${DEVICE}|${w}|${n}`)));
  return String(mac.getUint32(0) % 1e8).padStart(8, '0');
}
let turn = 0;
async function prepare() {
  const mine = ++turn, w = word(), n = lastNum() + 1, code = await sign(w, n);
  if (mine !== turn) return;
  num = n; used = false; text = `ML ${w} ${n} ${code}`;
  $('msg').textContent = text;
  $('sms').href = `sms:${$('tel').value.replace(/[^+\d]/g, '')}?body=${encodeURIComponent(text)}`;
  $('dwrap').hidden = cmd !== 'WARN';
  for (const b of $('cmds').children) b.setAttribute('aria-pressed', b.dataset.c === cmd);
}
// ---------- delivery tracking ----------
let track = null, timer;
function begin(via) {
  used = true;
  if (num > lastNum()) store.set('n', num);
  track = { n: num, text, via, sent: Date.now() };
  clearTimeout(timer);
  timer = setTimeout(() => {
    if (track && !track.bridge) $('help').textContent = 'Nothing has reached the bridge yet. If you sent the SMS, open MacroDroid on the receiving phone and check that the macro is on, the sender number matches and the web address is the one in Setup.';
  }, 45000);
  steps();
}
function steps() {
  const li = $('steps').children, t = track || {};
  const set = (i, cls, note) => { li[i].className = cls; li[i].lastElementChild.textContent = note; };
  const name = t.sent ? `${t.text.split(' ')[1]} number ${t.n}` : '';
  const byHand = t.sent && t.via === 'SMS' && !t.bridge;      // the page cannot see whether the SMS was sent
  set(0, byHand ? 'wait' : t.sent ? 'done' : '', byHand ? `${name} is ready. Send it from your phone` : t.sent ? `${name}, by ${t.via}` : 'Nothing sent yet');
  set(1, t.bridge ? 'done' : t.sent ? 'wait' : '', t.bridge ? clock(t.bridge) : t.sent ? 'Waiting' : '');
  set(2, t.reject ? 'fail' : t.box ? 'done' : t.bridge ? 'wait' : '', t.reject || (t.box ? clock(t.box) : t.bridge ? 'Waiting' : ''));
}
function sawCommand(body, title, at, live) {
  const m = /^ML\s+(\S+)\s+(\d{1,9})\s+\S+\s*$/i.exec(body);
  const via = title === 'dashboard' ? 'internet' : 'SMS';
  addLog(at, m ? `${m[1].toUpperCase()} received` : 'Message ignored: not a MedLock command', m ? `By ${via}, number ${m[2]}` : '');
  if (!m || !live) return;
  const n = +m[2];
  // A command sent from another device, or an old SMS sent again.
  if (!track || track.n !== n || track.box || track.reject) track = { n, text: body, via, sent: at };
  track.bridge = at; track.via = via;
  $('help').textContent = '';
  clearTimeout(timer);
  timer = setTimeout(() => {
    if (track && !track.box && !track.reject) $('help').textContent = 'The message arrived but the box did not answer. Check that Wokwi is running and visible, shows READY, and has the sketch copied with this pairing code.';
  }, 20000);
  if (n > lastNum()) { store.set('n', n); if (!used) prepare(); }
  steps();
}
function sawReport(body, at, live) {
  const lines = body.trim().split('\n');
  let s = null;
  try { s = JSON.parse(lines[lines.length - 1]); lines.pop(); } catch { /* a report without state */ }
  const okState = s && STATES[s.st] && LOADS[s.load];
  for (const l of lines) addLog(at, l.replace(/ \| /g, ', '), 'Box');
  if (okState) {
    const open = lines.lastIndexOf('Box online'), lost = lines.findLastIndex(l => l.startsWith('Signal lost'));
    box = { ...s, open: !!s.open, at, offline: lost > open };
    showBox();
    if (+s.n > lastNum()) { store.set('n', +s.n); if (!used) prepare(); }
  }
  if (!live || !track || !track.bridge || track.box || track.reject) return;
  const bad = lines.find(l => l.startsWith('REJECTED'));
  if (bad) track.reject = bad.replace('REJECTED: ', 'Rejected: ');
  else if (okState && +s.n >= track.n) track.box = at;
  else return;
  clearTimeout(timer);
  $('help').textContent = bad && /code/.test(bad) ? 'If you did not type the message by hand, the box probably has a different pairing code. Copy sketch.ino from Setup again.' : '';
  steps();
}

// ---------- activity log ----------
let log = [], cleared = +store.get('cleared') || 0;
function addLog(at, what, note) {
  if (at <= cleared) return;
  log.push({ at, what, note, i: log.length });
  if (log.length > 300) log = log.slice(-200);
}
function showLog() {
  const items = [...log].sort((a, b) => b.at - a.at || b.i - a.i).slice(0, 60).map(e => {
    const li = document.createElement('li'), t = document.createElement('time'), d = document.createElement('div'), s = document.createElement('small');
    t.textContent = clock(e.at); d.textContent = e.what; s.textContent = e.note; d.append(s); li.append(t, d); return li;
  });
  if (!items.length) { const li = document.createElement('li'); li.style.display = 'block'; li.textContent = 'Messages and box reports appear here.'; items.push(li); }
  $('log').replaceChildren(...items);
}

// ---------- live connection ----------
let es, seen = new Set(), retry;
function chip(cls, t) { $('link').className = 'chip ' + cls; $('link').textContent = t; }
function connect() {
  clearTimeout(retry); if (es) es.close();
  chip('', 'Connecting');
  const from = Date.now() - 3000;                 // older messages are history
  es = new EventSource(`${HOST}${channel},${channel}-out/sse?since=12h`);
  es.onopen = () => chip('on', 'Live');
  es.onmessage = e => {
    let m; try { m = JSON.parse(e.data); } catch { return; }
    if (m.event !== 'message' || seen.has(m.id)) return;
    seen.add(m.id);
    const at = m.time * 1000, live = at >= from, body = String(m.message || '');
    if (m.topic === channel) sawCommand(body, m.title, at, live); else sawReport(body, at, live);
    showLog();
  };
  es.onerror = () => {
    chip('off', 'Reconnecting');
    if (es.readyState === 2) retry = setTimeout(connect, 10000);
  };
}
document.addEventListener('visibilitychange', () => { if (!document.hidden && es && es.readyState !== 1) connect(); });
addEventListener('online', connect);
addEventListener('offline', () => chip('off', 'No internet'));

// ---------- controls ----------
$('cmds').innerHTML = CMDS.map(([c, l]) => `<button data-c="${c}">${l}</button>`).join('');
$('cmds').onclick = e => { const b = e.target.closest('button'); if (b) { cmd = b.dataset.c; $('say').textContent = ''; prepare(); } };
$('wd').oninput = prepare;
$('tel').value = store.get('tel') || '';
$('tel').oninput = () => { store.set('tel', $('tel').value); $('sms').href = `sms:${$('tel').value.replace(/[^+\d]/g, '')}?body=${encodeURIComponent(text)}`; };
$('copy').onclick = async () => { const t = text; begin('SMS'); await copy(t, 'say', 'Copied. Send it to the receiving phone. It works once: tap a command for a new one.'); };
$('sms').onclick = () => { begin('SMS'); $('say').textContent = 'Press send in your SMS app. If it did not open, use Copy SMS.'; };
$('net').onclick = async () => {
  $('net').disabled = true;
  if (used) await prepare();
  begin('internet'); $('say').textContent = '';
  try {
    // ntfy.sh refuses messages from web pages, so server.py on this computer passes them on.
    const r = await fetch('send', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ channel, text }) });
    const a = await r.json().catch(() => null);
    if (!a) throw 'noserver';
    if (!r.ok) throw a.bridge ?? 'refused';
    $('say').textContent = 'Sent over the internet.';
    prepare();
  } catch (e) {
    track = null; used = false; clearTimeout(timer); steps();
    $('say').textContent = e === 429 ? 'Not sent. The bridge is limiting messages. Wait a minute and try again.'
      : e === 0 ? 'Not sent. This computer could not reach the bridge. Check the internet.'
      : typeof e === 'number' ? `Not sent. The bridge answered with error ${e}.`
      : e === 'noserver' ? 'Not sent. This button needs the MedLock server. Start it with: python3 server.py and open http://localhost:8000. SMS works without it.'
      : e === 'refused' ? 'Not sent. The MedLock server refused the command. Reload the page and try again.'
      : 'Not sent. The MedLock server is not running. Start it with: python3 server.py';
  }
  $('net').disabled = false;
};
$('clear').onclick = () => { cleared = Date.now(); store.set('cleared', cleared); log = []; showLog(); };
$('pcopy').onclick = () => copy($('pair').value, 'psay', 'Copied. Paste it into Setup on your other device.');
$('psave').onclick = () => {
  if (!setPair($('pair').value.trim())) { $('psay').textContent = 'That is not a valid pairing code. Copy the whole code from the other device.'; return; }
  store.set('n', 0); store.set('cleared', 0); cleared = 0; box = null; track = null; log = []; seen = new Set(); clearTimeout(timer);
  $('hero').dataset.tone = 'none'; $('state').textContent = 'Waiting for the box'; $('heard').textContent = 'No report from the box yet'; $('hint').textContent = 'Start the Wokwi simulation, or press Check box.';
  $('flow').removeAttribute('class'); $('rtext').textContent = 'Relay'; for (const i of ['load', 'relay', 'lid', 'days']) $(i).textContent = '–'; $('help').textContent = '';
  steps(); showLog(); connect(); prepare();
  $('psay').textContent = 'Saved. The box and MacroDroid must use this code too.';
};
$('ucopy').onclick = () => copy(HOST + channel, 'msay', 'Address copied.');
$('bcopy').onclick = () => copy('{sms_message}', 'msay', 'Body copied.');
const FILES = {};
$('files').innerHTML = ['sketch.ino', 'diagram.json', 'libraries.txt'].map(f => `<button data-f="${f}">Copy ${f}</button>`).join('');
for (const b of $('files').children) fetch('simulation/' + b.dataset.f).then(r => { if (!r.ok) throw 0; return r.text(); }).then(t => { FILES[b.dataset.f] = t; }).catch(() => { });
$('files').onclick = e => {
  const f = e.target.dataset.f; if (!f) return;
  if (!FILES[f]) { $('fsay').textContent = `${f} did not load. Reload the page, or open it in the simulation folder on GitHub.`; return; }
  copy(FILES[f].replace('@SECRET@', secret).replace('@CHANNEL@', channel), 'fsay', f + ' copied.');
};
const TESTS = ['Load low, send Lock. After about 15 seconds the relay opens and the blue lamp goes out.', 'Send Unlock. The lamp comes back on.', 'Turn Load up to scanning, send Lock. The box waits and the lamp stays on.', 'Turn Load low again. After the quiet period it locks.', 'While locked, hold the red button for 2 seconds. Power returns for emergency use.', 'Send Unlock, then send an old SMS again. It is rejected.', 'Send Lock, then slide Signal to the right. The countdown stops.', 'Slide Lid to the right. The dashboard shows a tamper event and power does not change.'];
const ticks = new Set((store.get('ticks') || '').split(',').filter(Boolean));
$('checks').innerHTML = TESTS.map((t, i) => `<li><label><input type="checkbox" value="${i}" ${ticks.has('' + i) ? 'checked' : ''}><span>${t}</span></label></li>`).join('');
$('checks').onchange = e => { ticks[e.target.checked ? 'add' : 'delete'](e.target.value); store.set('ticks', [...ticks].join(',')); };

function route() {
  const v = ['control', 'setup', 'tests'].includes(location.hash.slice(1)) ? location.hash.slice(1) : 'control';
  for (const m of document.querySelectorAll('.view')) m.hidden = m.id !== v;
  for (const a of document.querySelectorAll('nav a')) a.hash === '#' + v ? a.setAttribute('aria-current', 'page') : a.removeAttribute('aria-current');
  scrollTo(0, 0);
}
addEventListener('hashchange', route);
route(); steps(); showLog(); prepare(); connect(); setInterval(ago, 5000);
