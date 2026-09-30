// SPDX-License-Identifier: Apache-2.0
// esp32-music-player web UI, the client of docs/WEB_API.md. Vanilla ES2019 without dependencies or a build step:
// the phone may be on the player's own access point. The www files are embedded in the firmware gzip-compressed;
// keep them under 80 KB raw (tools/mock_web_api.py --selftest checks it).
'use strict';

// ---- strings: "key|ru|en", {0} {1} are arguments
const S = {};
`skip|К содержимому|Skip to content
sections|Разделы|Sections
player|Плеер|Player
nav_now|Сейчас играет|Now playing
nav_files|Файлы|Files
nav_lib|Медиатека|Library
nav_eq|Эквалайзер|Equalizer
nav_set|Настройки|Settings
nav_scr|Скробблы|Scrobbles
nav_sys|Система|System
lang|Switch to English|Переключить на русский
retry|Повторить|Retry
online|На связи|Connected
offline|Нет связи с плеером|No connection to the player
rebooting|Плеер перезагружается…|The player is restarting…
back|Плеер снова на связи|The player is back
e_http|Ошибка {0}|Error {0}
cancel|Отмена|Cancel
download|Скачать|Download
rename|Переименовать|Rename
delete|Удалить|Delete
save|Сохранить|Save
create|Создать|Create
done|Готово|Done
of|из {0}|of {0}
left|осталось {0}|{0} left
units|Б КБ МБ ГБ ТБ|B KB MB GB TB
u_s|с|s
u_min|мин|min
u_h|ч|h
u_d|д|d
u_db|дБ|dB
u_hz|Гц|Hz
u_khz|кГц|kHz
u_bit|бит|bit
u_v|В|V
nothing|Ничего не играет|Nothing is playing
position|Позиция в треке|Track position
prev|Предыдущий трек|Previous track
next|Следующий трек|Next track
play|Играть|Play
pause|Пауза|Pause
volume|Громкость|Volume
shuffle|Перемешивание|Shuffle
rep_off|Повтор выключен|Repeat off
rep_all|Повтор всех треков|Repeat all
rep_one|Повтор одного трека|Repeat one
dsp|Через DSP|Via DSP
paused|На паузе|Paused
track_of|Трек {0} из {1}|Track {0} of {1}
bat|Батарея {0} %|Battery {0} %
bat_na|Батарея: нет данных|Battery: no data
charging|заряжается|charging
hours|примерно на {0} ч|about {0} h left
card_free|Карта: свободно {0}|Card: {0} free
card_none|Карта не вставлена|No card inserted
up_files|Загрузить файлы|Upload files
up_dir|Загрузить папку|Upload folder
mkdir|Новая папка|New folder
path|Путь|Path
root|Карта|Card
empty_dir|Пусто. Перетащите сюда файлы или папки.|Empty. Drop files or folders here.
up_note|Wi-Fi даёт 100–400 КБ/с: хватит на пару альбомов, медиатеку быстрее записать картридером.|Wi-Fi gives 100–400 KB/s: fine for a few albums, use a card reader for a library.
new_name|Новое имя|New name
folder_name|Имя новой папки|New folder name
del_q|Удалить «{0}»?|Delete "{0}"?
del_dir_q|Удалить папку «{0}» со всем содержимым?|Delete the folder "{0}" with all its content?
bad_name|Нельзя {0}, точку или пробел в конце|Not allowed: {0}, a trailing dot or space
q_run|Загружено файлов: {0} из {1}|Uploaded files: {0} of {1}
q_end|Загрузка завершена: {0} из {1}|Upload finished: {0} of {1}
q_errs|ошибок: {0}|errors: {0}
q_retry|Повторить ошибки|Retry failed
q_clear|Убрать список|Clear list
q_cancel|Отменить всё|Cancel all
st_wait|В очереди|Queued
st_done|Готово|Done
st_cancel|Отменено|Cancelled
st_err|Ошибка: {0}|Error: {0}
st_fin|Записывается на карту…|Writing to the card…
lib_idle|Медиатека готова|The library is ready
lib_scan|Идёт сканирование|Scanning
lib_seen|Просмотрено файлов: {0}|Files checked: {0}
lib_prog|Просмотрено файлов: {0} из {1}|Files checked: {0} of {1}
lib_tracks|Треков в медиатеке: {0}|Tracks in the library: {0}
lib_quick|Быстрое обновление|Quick rescan
lib_full|Полное пересканирование|Full rescan
lib_note|Быстрое находит новые и изменённые файлы, полное перечитывает все теги.|Quick finds new and changed files, full re-reads all tags.
lib_done|Сканирование завершено|Scan finished
eq_on|Эквалайзер включён: {0}|Equalizer on: {0}
eq_offs|Эквалайзер выключен|Equalizer off
eq_offn|Эквалайзер выключен, выбран {0}|Equalizer off, {0} selected
eq_none|Своих пресетов пока нет, добавьте профиль AutoEQ ниже|No presets of your own yet, add an AutoEQ profile below
eq_off|Выключить|Turn off
eq_onb|Включить|Turn on
eq_use|Включить|Use
eq_bi|встроенный|built-in
eq_ed|Добавить или изменить пресет|Add or edit a preset
eq_name|Название|Name
eq_openf|Открыть файл|Open file
eq_text|Текст ParametricEQ.txt|ParametricEQ.txt text
eq_save|Сохранить на плеер|Save to the player
eq_hint|ParametricEQ.txt из базы AutoEQ. Пресет с тем же названием заменится.|ParametricEQ.txt from the AutoEQ database. A preset with the same name is replaced.
eq_saved|Пресет сохранён, полос: {0}|Preset saved, bands: {0}
eq_sum|Предусиление {0}, полос: {1}|Preamp {0}, bands: {1}
eq_nofilt|Не найдено ни одного фильтра|No filters found
eq_curve|АЧХ пресета|Preset frequency response
eq_big|Файл слишком большой|The file is too big
set_n|Изменений: {0}|Changes: {0}
set_none|Изменений нет|No changes
reset|Сбросить|Revert
saved|Настройки сохранены|Settings saved
rejected|Плеер не принял: {0}|The player rejected: {0}
pass_ph|Не меняется|Unchanged
mode_q|Wi-Fi выключится, и страница перестанет отвечать. Сохранить?|Wi-Fi turns off and this page stops responding. Save?
g_out|Выход и воспроизведение|Output and playback
g_sound|Звук|Sound
g_bt|Bluetooth|Bluetooth
g_wifi|Wi-Fi|Wi-Fi
g_disp|Экран|Display
g_ctl|Управление|Controls
g_sys|Система|System
g_adv|Для опытных: все ключи settings.ini|Advanced: every key of settings.ini
scr_n|Записей в журнале: {0}|Entries in the log: {0}
scr_empty|Журнал пуст|The log is empty
scr_clr|Очистить журнал|Clear the log
scr_note|Журнал в формате Rockbox: загрузите его в ListenBrainz или Last.fm и очистите.|Rockbox format: submit it to ListenBrainz or Last.fm, then clear it.
scr_clr_q|Очистить журнал? Сначала загрузите скробблы.|Clear the log? Submit the scrobbles first.
sys_fw|Прошивка {0}|Firmware {0}
sys_board|Плата|Board
sys_dac|ЦАП|DAC
sys_idf|ESP-IDF|ESP-IDF
sys_ram|Свободно RAM|Free RAM
sys_psram|Свободно PSRAM|Free PSRAM
sys_up|Работает|Uptime
sys_wifi|Wi-Fi|Wi-Fi
sys_addr|Адрес|Address
wifi_ap|своя точка доступа «{0}», клиентов: {1}|own access point "{0}", clients: {1}
wifi_sta|сеть «{0}»|network "{0}"
ota_t|Обновление прошивки|Firmware update
ota_pick|Выбрать firmware.bin|Choose firmware.bin
ota_go|Установить|Install
ota_note|Файл из релиза для своей платы. Если он не пройдёт самопроверку, вернётся старая прошивка.|From the release for your board. If it fails its self-test, the old firmware returns.
ota_bad|это не прошивка ESP32|not an ESP32 firmware image
ota_q|Установить {0} ({1})? Плеер перезагрузится.|Install {0} ({1})? The player restarts.
ota_up|Загрузка {0} %, {1}/с|Uploading {0} %, {1}/s
ota_ok|Плеер снова на связи, прошивка {0}|The player is back, firmware {0}
ota_same|Осталась {0}: новая прошивка не прошла самопроверку|Still {0}: the new firmware failed its self-test
reboot|Перезагрузить|Restart
reboot_q|Перезагрузить плеер?|Restart the player?
wired|Провод|Wired
bluetooth|Bluetooth|Bluetooth
wifi|Wi-Fi|Wi-Fi
off|Выключен|Off
all|Все треки|All tracks
one|Один трек|One track
track|По трекам|Track
album|По альбомам|Album
auto|Авто|Auto
dark|Тёмная|Dark
light|Светлая|Light
contrast|Контрастная|High contrast
ru|Русский|Русский
en|English|English
seek|Перемотка|Seek`.split('\n').forEach(l => { const p = l.split('|'); S[p[0]] = p.slice(1); });

// Settings "key|group|type|ru|en|extra", keys and ranges as in docs/WEB_API.md. Types: b switch, n number (extra
// "min:max:step:unit"), e choice (extra: S keys), s text, p write-only secret. Keys not listed here (EQ bands, values
// the firmware manages, keys of a newer firmware) go to the collapsed advanced group as text fields.
const META = `mode|out|e|Режим выхода|Output mode|wired,bluetooth,wifi
volume_max_db|out|n|Предел громкости (защита слуха)|Volume limit (hearing protection)|-60:0:1:u_db
volume_start_max_db|out|n|Громкость при включении не выше|Start volume at most|-96:0:1:u_db
gapless|out|b|Без пауз между треками|Gapless playback
resume_on_start|out|b|Продолжать с того же места|Resume where you left off
shuffle|out|b|Перемешивание|Shuffle
repeat|out|e|Повтор|Repeat|off,all,one
dsp.eq_enabled|sound|b|Эквалайзер|Equalizer
dsp.rg_mode|sound|e|ReplayGain|ReplayGain|off,track,album,auto
dsp.rg_preamp_db|sound|n|Предусиление ReplayGain|ReplayGain preamp|-30:30:0.5:u_db
dsp.rg_fallback_db|sound|n|Усиление файлов без ReplayGain|Gain without ReplayGain tags|-30:30:0.5:u_db
dsp.rg_prevent_clip|sound|b|Без клиппинга по пику|Prevent clipping by peak
dsp.crossfeed_enabled|sound|b|Кроссфид|Crossfeed
dsp.crossfeed_fcut_hz|sound|n|Частота кроссфида|Crossfeed cutoff|300:2000:10:u_hz
dsp.crossfeed_level_db|sound|n|Уровень кроссфида|Crossfeed level|1:15:0.5:u_db
dsp.limiter_enabled|sound|b|Лимитер|Limiter
bt_sbc_xq|bt|b|SBC-XQ, 452 кбит/с|SBC-XQ, 452 kbps
bt_auto_reconnect|bt|b|Подключаться к последним наушникам|Reconnect to the last headphones
wifi_ap_mode|wifi|b|Своя точка доступа (иначе сеть ниже)|Own access point (else the network below)
wifi_ssid|wifi|s|Сеть Wi-Fi|Wi-Fi network
wifi_pass|wifi|p|Пароль сети|Network password
device_name|wifi|s|Имя в сети (http://имя.local)|Network name (http://name.local)
brightness|disp|n|Яркость|Brightness|1:100:1:%
auto_brightness|disp|b|Автояркость|Auto brightness
screen_timeout_s|disp|n|Гасить экран через (0 = никогда)|Screen off after (0 = never)|0:3600:5:u_s
theme|disp|e|Тема|Theme|dark,light,contrast
lang|disp|e|Язык плеера|Player language|ru,en
wheel_reverse|ctl|b|Колесо в обратную сторону|Reverse wheel direction
wheel_role|ctl|e|Колесо на экране «Сейчас играет»|Wheel on Now playing|volume,seek
hold_allows_volume|ctl|b|Громкость при блокировке|Volume while on hold
headset_buttons|ctl|b|Кнопки гарнитуры|Headset buttons
sleep_timer_default_min|ctl|n|Таймер сна по умолчанию (0 = нет)|Default sleep timer (0 = off)|0:600:5:u_min
auto_off_min|sys|n|Выключение после паузы через (0 = никогда)|Power off after a pause of (0 = never)|0:600:1:u_min
scrobble_log|sys|b|Вести .scrobbler.log|Keep .scrobbler.log
library_ignore_articles|sys|b|Сортировать без артиклей (The, A)|Ignore articles in sorting (The, A)`.split('\n').map(l => l.split('|'));
const GROUPS = ['out', 'sound', 'bt', 'wifi', 'disp', 'ctl', 'sys'];
const HIDE = ['version', 'volume_db'];   // read-only; the live volume is on Now playing
const CODECS = { wav: 'WAV', aiff: 'AIFF', flac: 'FLAC', mp3: 'MP3', vorbis: 'Vorbis', opus: 'Opus', aac: 'AAC',
  alac: 'ALAC', wavpack: 'WavPack', ape: 'APE', dsf: 'DSF', dff: 'DFF' };
const REP = { off: 0, all: 1, one: 2 };   // POST /api/player "repeat" values
const FS = 48000, EQ_MAX = 10;   // preview sample rate; DSP_MAX_BANDS
const AUDIO = /\.(flac|mp3|wav|aiff?|og[ga]|opus|m4[ab]|aac|alac|dsf|dff|wv|ape)$/i;
const JUNK = /^(\.ds_store|thumbs\.db|desktop\.ini|\._.*)$/i, BADCH = '/ \\ : * ? " < > |', NB = ' ';

// ---- helpers
const $ = id => document.getElementById(id);
const $$ = s => document.querySelectorAll(s);
const tx = (id, s) => { $(id).textContent = s; };
let lang = 'ru', view = '';
try { if (localStorage.getItem('lang') === 'en') lang = 'en'; } catch (_) { /* storage blocked */ }
const L = a => a[lang === 'en' ? 1 : 0];
const t = (k, ...a) => a.reduce((r, v, i) => r.split('{' + i + '}').join(v), S[k] ? L(S[k]) : k);
const esc = s => String(s == null ? '' : s).replace(/[&<>"']/g, c => '&#' + c.charCodeAt(0) + ';');
const et = (k, ...a) => esc(t(k, ...a));
const ico = (n, c) => `<svg class="i ${c || ''}" aria-hidden="true"><use href="#i-${n}"/></svg>`;
const loc = () => (lang === 'en' ? 'en-US' : 'ru-RU');
const num = (x, d) => Number(x).toLocaleString(loc(), { maximumFractionDigits: d || 0 }).replace('-', '−');
const un = k => NB + t(k);
const dB = v => num(v, 1) + un('u_db');
const qs = o => '?' + Object.keys(o).map(k => encodeURIComponent(k) + '=' + encodeURIComponent(o[k])).join('&');
const sleep = ms => new Promise(r => setTimeout(r, ms));
function bytes(n) {
  let i = 0;
  for (n = Math.max(0, +n || 0); n >= 1024 && i < 4; i++) n /= 1024;
  return num(n, i && n < 100 ? 1 : 0) + NB + t('units').split(' ')[i];
}
function clock(ms) {
  const s = Math.max(0, Math.floor((+ms || 0) / 1000)), h = Math.floor(s / 3600);
  const p = v => String(v).padStart(2, '0');
  return (h ? h + ':' + p(Math.floor(s / 60) % 60) : Math.floor(s / 60)) + ':' + p(s % 60);
}
function dur(x) {
  const s = Math.max(0, Math.round(+x || 0)), d = Math.floor(s / 86400), h = Math.floor(s / 3600) % 24;
  const m = Math.floor(s / 60) % 60;
  if (d) return d + un('u_d') + ' ' + h + un('u_h');
  if (h) return h + un('u_h') + ' ' + m + un('u_min');
  return m ? m + un('u_min') : s + un('u_s');
}
const bar = (id, p) => { $(id).style.width = Math.max(0, Math.min(100, p || 0)) + '%'; };
const coll = new Intl.Collator(undefined, { numeric: true, sensitivity: 'base' });
const validName = n => !!n && n.length < 256 && !/^\.\.?$|[\\/:*?"<>|\x00-\x1f]|[. ]$/.test(n);
const BOOLS = [['true', 'false'], ['1', '0'], ['on', 'off'], ['yes', 'no']];
const boolPair = v => BOOLS.find(p => p.indexOf(String(v).toLowerCase()) >= 0);
const boolRepr = (on, orig) => (boolPair(orig) || BOOLS[0])[on ? 0 : 1];   // keep the stored style ("1"/"0", ...)
const hasFiles = e => !!e.dataTransfer && [].indexOf.call(e.dataTransfer.types || [], 'Files') >= 0;
const readAs = (blob, text) => new Response(blob)[text ? 'text' : 'arrayBuffer']();

// ---- toasts and dialogs
function toast(msg, kind) {
  const box = $('toasts'), el = document.createElement('div'), close = () => el.remove();
  el.className = 'toast ' + (kind || '');
  el.setAttribute('role', kind === 'err' ? 'alert' : 'status');
  el.textContent = msg;
  box.appendChild(el);
  if (box.children.length > 4) box.firstChild.remove();
  setTimeout(close, kind === 'err' ? 8000 : 4000);
}
const fail = e => toast((e && e.message) || String(e), 'err');
const ok = k => toast(t(k), 'ok');
const badName = () => toast(t('bad_name', BADCH), 'err');
// Confirm (true or null) or prompt (text or null); browser dialogs where <dialog> is missing.
function ask(msg, o = {}) {
  const d = $('dlg'), inp = $('dlg-i'), b = $('dlg-ok');
  if (!d.showModal) return Promise.resolve(o.input ? prompt(msg, o.value || '') : confirm(msg) || null);
  tx('dlg-m', msg);
  inp.hidden = !o.input;
  inp.value = o.value || '';
  inp.setAttribute('aria-label', msg);
  b.textContent = o.ok;
  b.className = 'btn ' + (o.danger ? 'danger' : 'pri');
  d.showModal();
  if (o.input) {
    inp.focus();
    inp.setSelectionRange(0, o.sel || inp.value.length);
  } else (o.danger ? $('dlg-no') : b).focus();
  // Resolve from submit/cancel directly: Chromium fires "close" only on the next animation frame.
  return new Promise(res => {
    const f = b.form, end = v => {
      f.onsubmit = d.oncancel = d.onclose = $('dlg-no').onclick = null;
      if (d.open) d.close();
      res(v);
    };
    f.onsubmit = e => { e.preventDefault(); end(o.input ? inp.value : true); };
    $('dlg-no').onclick = d.oncancel = d.onclose = () => end(null);
  });
}

// ---- API
function E(msg, status) { const e = new Error(msg); e.status = status; return e; }
async function api(method, path, o = {}) {
  const ctl = new AbortController(), init = { method, headers: {}, cache: 'no-store' };
  const tm = setTimeout(() => ctl.abort(), o.timeout || 10000);
  let r, txt, j = {};
  init.signal = ctl.signal;
  if (o.json) { init.body = JSON.stringify(o.json); init.headers['Content-Type'] = 'application/json'; }
  if (o.body != null) { init.body = o.body; init.headers['Content-Type'] = 'text/plain; charset=utf-8'; }
  try { r = await fetch(path + (o.q ? qs(o.q) : ''), init); txt = await r.text(); }
  catch (_) { throw E(t('offline'), 0); }
  finally { clearTimeout(tm); }
  try { j = (txt && JSON.parse(txt)) || {}; } catch (_) { /* text answer */ }
  if (!r.ok) throw E(j.error || t('e_http', r.status), r.status);
  return o.text ? txt : j;
}
// POST with upload progress (fetch has none). Returns {p, abort}; abort rejects with status -1.
function send(url, blob, onprog) {
  const x = new XMLHttpRequest();
  const p = new Promise((res, rej) => {
    x.open('POST', url);
    x.setRequestHeader('Content-Type', 'application/octet-stream');
    x.upload.onprogress = e => onprog(e.loaded, blob.size);
    x.onload = () => {
      let j = {};
      try { j = JSON.parse(x.responseText) || {}; } catch (_) { /* not JSON */ }
      if (x.status >= 200 && x.status < 300) res(j); else rej(E(j.error || t('e_http', x.status), x.status));
    };
    x.onerror = () => rej(E(t('offline'), 0));
    x.onabort = () => rej(E(t('st_cancel'), -1));
    x.send(blob);
  });
  return { p, abort: () => x.abort() };
}

// ---- status: every second while visible, backoff to 15 s on errors. The ESP32 HTTP server serves one request
// at a time, so polling pauses while an upload or OTA runs (busy > 0).
let st = {}, online = null, fails = 0, pollT = 0, polling = false, busy = 0, rebooting = false;
async function poll() {
  clearTimeout(pollT);
  if (polling || document.visibilityState === 'hidden') return;
  if (busy) { pollT = setTimeout(poll, 1000); return; }
  polling = true;
  let s = null;
  try { s = await api('GET', '/api/status', { timeout: 4000 }); fails = 0; } catch (_) { fails++; }
  polling = false;
  setOnline(!fails);
  if (s) onStatus(s);
  if (document.visibilityState !== 'hidden') pollT = setTimeout(poll, fails ? Math.min(15000, 1000 << fails) : 1000);
}
function setOnline(on) {
  const was = online;
  online = on;
  $('conn').className = 'dot ' + (on ? 'on' : 'off');
  $('conn').setAttribute('aria-label', t(on ? 'online' : 'offline'));
  $('offline').hidden = on;
  tx('off-t', t(rebooting ? 'rebooting' : 'offline'));
  if (!on && was !== false) tx('live', t(rebooting ? 'rebooting' : 'offline'));
  if (on && was === false && !rebooting) ok('back');
  if (on && was !== true) sendTime();   // first contact and every return: the player's clock resets on reboot
  if (was !== on) { renderNow(); renderLib(); }
}
// The ESP32 has no battery-backed clock: give it ours so scrobble timestamps are real (POST /api/time).
let timeAt = 0;
function sendTime() {
  if (Date.now() - timeAt < 3000) return;   // setOnline and waitBack may both ask for it
  timeAt = Date.now();
  api('POST', '/api/time', { json: { unix: Math.floor(timeAt / 1000) }, timeout: 4000 })
    .catch(() => { /* an older firmware or a busy player: the next reconnect tries again */ });
}
function onStatus(s) {
  const scan = x => !!(x.library && x.library.scanning), was = scan(st);
  st = s;
  if (was && !scan(st)) ok('lib_done');
  if (view === 'now') renderNow();
  if (view === 'lib') renderLib();
  if (view === 'sys') sysRender();
}
$('retry').onclick = () => { fails = 0; poll(); };
document.addEventListener('visibilitychange', poll);

// ---- now playing
const hasBat = b => !!b && b.present !== false && b.percent != null;
const batLine = b => [b.charging && t('charging'), b.volts && num(b.volts, 2) + un('u_v'),
  !b.charging && b.hours_left_estimate && t('hours', b.hours_left_estimate)].filter(Boolean).join(' · ');
function fmtLine(p) {
  const sr = +p.sample_rate || 0, c = CODECS[p.codec] || String(p.codec || '').toUpperCase();
  if (p.bits === 1 && sr) return [c, 'DSD' + Math.round(sr / 44100)].join(' · ');   // DoP: 2822400 Hz is DSD64
  return [c, sr && num(sr / 1000, 1) + un('u_khz'), p.bits && p.bits + un('u_bit')].filter(Boolean).join(' · ');
}
const sk = $('np-seek'), vo = $('np-vol'), shb = $('np-shuf'), rpb = $('np-rep');
let seekDrag = false, volHold = 0, volT = 0;
function renderNow() {
  const p = st.player || {}, on = online === true, play = p.state === 'playing';
  const has = !!p.title || (!!p.state && p.state !== 'stopped');
  const b = st.battery, s = st.storage, dms = +p.duration_ms || 0, pb = $('np-play'), f = fmtLine(p);
  const bd = [], badge = (x, c) => bd.push(`<span class="badge ${c || ''}">${esc(x)}</span>`);
  tx('np-title', has ? p.title || '—' : t('nothing'));
  $('np-title').className = 'np-t' + (has ? '' : ' none');
  tx('np-sub', [p.artist, p.album].filter(Boolean).join(' · '));
  if (has) {
    if (f) badge(f);
    if (p.bitperfect) badge('Bit-perfect', 'good'); else badge(t('dsp'));
    if (p.state === 'paused') badge(t('paused'));
    if (p.queue_length > 0) badge(t('track_of', (p.queue_index || 0) + 1, p.queue_length));
  }
  $('np-badges').innerHTML = bd.join('');
  sk.max = String(Math.round(dms / 1000));
  sk.disabled = !on || !dms;
  if (!seekDrag) { sk.value = String(Math.round((+p.position_ms || 0) / 1000)); tx('np-pos', clock(p.position_ms)); }
  tx('np-dur', clock(dms));
  pb.querySelector('use').setAttribute('href', play ? '#i-pause' : '#i-play');
  pb.title = t(play ? 'pause' : 'play');
  pb.setAttribute('aria-label', pb.title);
  pb.disabled = $('np-prev').disabled = $('np-next').disabled = vo.disabled = shb.disabled = rpb.disabled = !on;
  const rp = REP[p.repeat] != null ? p.repeat : 'off';
  shb.setAttribute('aria-pressed', !!p.shuffle);
  rpb.querySelector('use').setAttribute('href', rp === 'one' ? '#i-rep1' : '#i-rep');
  rpb.classList.toggle('on', rp !== 'off');
  rpb.title = t('rep_' + rp);
  rpb.setAttribute('aria-label', rpb.title);
  if (p.volume_max_db != null && +p.volume_max_db <= 0) vo.max = String(p.volume_max_db);
  if (Date.now() > volHold && p.volume_db != null) vo.value = String(p.volume_db);
  tx('np-vol-v', dB(vo.value));
  tx('st-bat', hasBat(b) ? t('bat', b.percent) : t('bat_na'));
  tx('st-bat2', hasBat(b) ? batLine(b) : '');
  const sd = !!s && s.mounted !== false && s.total_bytes > 0;
  tx('st-sd', sd ? t('card_free', bytes(s.free_bytes)) : t('card_none'));
  tx('st-sd2', sd ? [t('of', bytes(s.total_bytes)), s.fs_type].filter(Boolean).join(' · ') : '');
  bar('st-sd-bar', sd && (s.total_bytes - s.free_bytes) * 100 / s.total_bytes);
}
async function cmd(c, v, quiet) {
  try {
    await api('POST', '/api/player', { json: v == null ? { cmd: c } : { cmd: c, value: v }, timeout: 5000 });
    if (!quiet) setTimeout(poll, 150);
  } catch (e) { fail(e); }
}
sk.oninput = () => { seekDrag = true; tx('np-pos', clock(sk.value * 1000)); };
sk.onchange = async () => { await cmd('seek', sk.value * 1000); seekDrag = false; };
vo.oninput = () => {
  volHold = Date.now() + 1500;
  tx('np-vol-v', dB(vo.value));
  if (!volT) volT = setTimeout(() => { volT = 0; cmd('volume', +vo.value, true); }, 200);   // at most 5 per second
};
vo.onchange = () => { volHold = Date.now() + 1500; clearTimeout(volT); volT = 0; cmd('volume', +vo.value, true); };
$('np-play').onclick = () => cmd((st.player || {}).state === 'playing' ? 'pause' : 'play');
$('np-prev').onclick = () => cmd('prev');
$('np-next').onclick = () => cmd('next');
// shuffle 0/1, repeat 0 off / 1 all / 2 one; shown at once, the next status confirms it
shb.onclick = () => { const p = st.player || {}; p.shuffle = !p.shuffle; renderNow(); cmd('shuffle', p.shuffle ? 1 : 0); };
rpb.onclick = () => {
  const p = st.player || {}, n = ((REP[p.repeat] || 0) + 1) % 3;
  p.repeat = Object.keys(REP)[n];
  renderNow();
  cmd('repeat', n);
};

// ---- files
let fPath = '/', fEnt = [], fSeq = 0;
const norm = p => '/' + String(p || '').split('/').filter(x => x && x !== '.' && x !== '..').join('/');
const join = (d, n) => (d === '/' ? '' : d) + '/' + n;
const fHash = p => '#files:' + encodeURIComponent(p);
async function loadFiles(path) {
  const seq = ++fSeq;
  path = norm(path);
  try {
    const r = await api('GET', '/api/files', { q: { path }, timeout: 20000 });
    if (seq !== fSeq) return;
    fPath = norm(r.path || path);
    fEnt = (r.entries || []).filter(e => e && e.name)
      .sort((a, b) => (a.type === 'dir' ? 0 : 1) - (b.type === 'dir' ? 0 : 1) || coll.compare(a.name, b.name));
    renderFiles();
  } catch (e) {
    if (seq !== fSeq) return;
    fail(e);
    if (e.status === 404 && path !== '/') location.hash = fHash(path.slice(0, path.lastIndexOf('/')) || '/');
  }
}
const ibtn = (act, i, icon, label, name, cls) => `<button class="ib ${cls || ''}" data-act="${act}" data-i="${i}" ` +
  `aria-label="${label} ${name}" title="${label}">${ico(icon)}</button>`;
function renderFiles() {
  const parts = fPath.split('/').filter(Boolean), tD = et('download');
  const crumb = (label, path, last) => (last ? `<span aria-current="page">${label}</span>`
    : `<a href="${esc(fHash(path))}">${label}</a>`);
  const items = [crumb(ico('sd') + et('root'), '/', !parts.length)];
  parts.forEach((p, i) => {
    items.push(ico('chev') + crumb(esc(p), '/' + parts.slice(0, i + 1).join('/'), i === parts.length - 1));
  });
  $('f-crumbs').innerHTML = '<ol><li>' + items.join('</li><li>') + '</li></ol>';
  $('f-list').innerHTML = fEnt.map((e, i) => {
    const n = esc(e.name), nm = `<span class="nm" title="${n}">${n}</span>`, dir = e.type === 'dir';
    const main = dir ? `<button class="li-main" data-act="open" data-i="${i}">${ico('folder', 'dir')}${nm}</button>`
      : `<div class="li-main">${ico(AUDIO.test(e.name) ? 'note' : 'file')}${nm}` +
        `<span class="meta">${e.size != null ? bytes(e.size) : ''}</span></div>`;
    const href = esc('/api/download' + qs({ path: join(fPath, e.name) }));
    const dl = dir ? '' : `<a class="ib" href="${href}" download="${n}" aria-label="${tD} ${n}" title="${tD}">` +
      `${ico('down')}</a>`;
    return `<li>${main}<span class="act">${dl}${ibtn('ren', i, 'edit', et('rename'), n)}` +
      `${ibtn('del', i, 'trash', et('delete'), n, 'bad')}</span></li>`;
  }).join('');
  $('f-empty').hidden = fEnt.length > 0;
}
$('f-list').onclick = async ev => {
  const b = ev.target.closest('[data-act]'), e = b && fEnt[+b.dataset.i], dir = fPath;
  if (!e) return;
  const p = join(dir, e.name), isDir = e.type === 'dir', dot = isDir ? -1 : e.name.lastIndexOf('.');
  if (b.dataset.act === 'open') { location.hash = fHash(p); return; }
  try {
    if (b.dataset.act === 'ren') {
      let n = await ask(t('new_name'), { input: true, value: e.name, sel: dot > 0 && dot, ok: t('rename') });
      if (n == null || (n = n.trim()) === e.name) return;
      if (!validName(n)) return badName();
      await api('POST', '/api/rename', { q: { from: p, to: join(dir, n) } });
    } else {
      if (!(await ask(t(isDir ? 'del_dir_q' : 'del_q', e.name), { ok: t('delete'), danger: true }))) return;
      await api('DELETE', '/api/files', { q: isDir ? { path: p, recursive: 1 } : { path: p }, timeout: 120000 });
    }
    ok('done');
  } catch (x) { fail(x); }
  loadFiles(fPath);
};
$('f-mkdir').onclick = async () => {
  let n = await ask(t('folder_name'), { input: true, ok: t('create') });
  if (n == null || !(n = n.trim())) return;
  if (!validName(n)) return badName();
  try {
    await api('POST', '/api/mkdir', { q: { path: join(fPath, n) } });
    ok('done');
    loadFiles(fPath);
  } catch (e) { fail(e); }
};
$('f-up').onclick = () => $('f-in').click();
$('f-updir').onclick = () => $('f-indir').click();
$('f-in').onchange = $('f-indir').onchange = e => {
  const fs = Array.from(e.target.files || []);
  e.target.value = '';
  addUploads(fs.map(f => ({ f, rel: f.webkitRelativePath || f.name })), fPath);
};
if (!('webkitdirectory' in $('f-indir'))) $('f-updir').hidden = true;

// Drag and drop with folders. webkitGetAsEntry() must run inside the drop event, before any await.
async function collect(dt) {
  const out = [], ents = dt.items && dt.items[0] && dt.items[0].webkitGetAsEntry
    ? Array.from(dt.items).map(i => i.webkitGetAsEntry()).filter(Boolean) : null;
  const walk = async (en, pre) => {
    if (en.isFile) out.push({ f: await new Promise((res, rej) => en.file(res, rej)), rel: pre + en.name });
    else if (en.isDirectory) {
      const rd = en.createReader();   // returns the folder in batches
      for (let batch; (batch = await new Promise((res, rej) => rd.readEntries(res, rej))).length;) {
        for (const c of batch) await walk(c, pre + en.name + '/');
      }
    }
  };
  if (!ents) return Array.from(dt.files || []).map(f => ({ f, rel: f.name }));
  for (const en of ents) await walk(en, '');
  return out;
}
let dragN = 0;
const vf = $('v-files'), fd = $('f-drop');
vf.ondragenter = e => { if (hasFiles(e)) { e.preventDefault(); dragN++; fd.classList.add('drag'); } };
vf.ondragleave = () => { if (--dragN <= 0) { dragN = 0; fd.classList.remove('drag'); } };
vf.ondrop = e => {
  if (!hasFiles(e)) return;
  e.preventDefault();
  dragN = 0;
  fd.classList.remove('drag');
  collect(e.dataTransfer).then(l => addUploads(l, fPath), fail);
};
['dragover', 'drop'].forEach(n => window.addEventListener(n, e => { if (hasFiles(e)) e.preventDefault(); }));

// ---- upload queue: one file at a time; existing files are replaced
const Q = { items: [], run: false, speed: 0 };
function addUploads(list, dir) {
  list.filter(x => x.f && !JUNK.test(x.rel.slice(x.rel.lastIndexOf('/') + 1)))
    .forEach(x => {
      const bad = !x.rel.split('/').every(validName);
      Q.items.push({ f: x.f, rel: x.rel, dest: join(dir, x.rel), size: x.f.size, done: 0,
        st: bad ? 'err' : 'wait', err: bad ? t('bad_name', BADCH) : '' });
    });
  qRender();
  pump();
}
async function pump() {
  if (Q.run) return;
  Q.run = true;
  busy++;
  try {
    for (let it; (it = Q.items.find(x => x.st === 'wait'));) await upOne(it);
  } finally {
    Q.run = false;
    busy--;
    qSum();
    if (view === 'files') loadFiles(fPath);
    poll();
  }
}
function upOne(it) {
  const u = send('/api/upload' + qs({ path: it.dest }), it.f, l => {
    const now = performance.now(), v = (Math.min(l, it.size) - it.lb) * 1000 / (now - it.lt);
    it.done = Math.min(l, it.size);
    if (now - it.lt >= 500) {   // speed smoothed over half-second windows
      Q.speed = Q.speed ? Q.speed * 0.7 + v * 0.3 : v;
      it.lt = now;
      it.lb = it.done;
    }
    qRow(it);
  });
  Object.assign(it, { st: 'up', lt: performance.now(), lb: 0, abort: u.abort });
  qRow(it);
  return u.p.then(() => { it.st = 'done'; it.done = it.size; },
    e => { it.st = e.status === -1 ? 'cancel' : 'err'; it.err = e.message; })
    .then(() => { it.abort = null; qRow(it); });
}
function qRender() {
  const ul = $('q-list');
  $('q').hidden = !Q.items.length;
  ul.textContent = '';
  Q.items.forEach((it, i) => {
    const n = esc(it.rel);
    it.el = ul.appendChild(document.createElement('li'));
    it.el.innerHTML = `<span class="nm" title="${n}">${n}</span><span class="meta">${bytes(it.size)}</span>` +
      `${ibtn('x', i, 'x', et('cancel'), n)}<div class="bar"><i></i></div><span class="st"></span>`;
    qRow(it, true);
  });
  qSum();
}
const rate = left => (!Q.speed ? '' : ' · ' + bytes(Q.speed) + '/' + t('u_s') + ' · ' + t('left', dur(left / Q.speed)));
function qRow(it, noSum) {
  const li = it.el, up = it.st === 'up', pct = it.size ? it.done * 100 / it.size : 0;
  if (!li) return;
  li.className = it.st;
  li.querySelector('button').hidden = !up && it.st !== 'wait';
  li.querySelector('.bar').hidden = !up;
  li.querySelector('.bar i').style.width = pct + '%';
  li.querySelector('.st').textContent = !up ? t('st_' + it.st, it.err)
    : pct < 100 ? Math.floor(pct) + NB + '%' + rate(it.size - it.done) : t('st_fin');
  if (!noSum) qSum();
}
function qSum() {
  const a = Q.items.filter(x => x.st !== 'cancel'), sum = f => a.reduce((s, x) => s + f(x), 0);
  const errs = sum(x => x.st === 'err'), tot = sum(x => x.size), left = sum(x => (/wait|up/.test(x.st) ? x.size - x.done : 0));
  const got = sum(x => (x.st === 'done' ? x.size : x.st === 'up' ? x.done : 0));
  const done = sum(x => x.st === 'done');
  tx('q-title', t(Q.run ? 'q_run' : 'q_end', done, a.length) + (errs ? ', ' + t('q_errs', errs) : ''));
  tx('q-sum', bytes(got) + ' ' + t('of', bytes(tot)) + (Q.run ? rate(left) : ''));
  bar('q-bar', tot ? got * 100 / tot : 100);
  $('q-cancel').hidden = !Q.run;
  $('q-retry').hidden = Q.run || !errs;
  $('q-clear').hidden = Q.run;
}
$('q-list').onclick = ev => {
  const b = ev.target.closest('button'), it = b && Q.items[+b.dataset.i];
  if (it && it.abort) it.abort();
  else if (it && it.st === 'wait') { it.st = 'cancel'; qRow(it); }
};
$('q-cancel').onclick = () => {
  Q.items.forEach(it => { if (it.st === 'wait') it.st = 'cancel'; else if (it.abort) it.abort(); });
  qRender();
};
$('q-clear').onclick = () => { Q.items = []; qRender(); };
$('q-retry').onclick = () => {
  Q.items.forEach(x => { if (x.st === 'err') Object.assign(x, { st: 'wait', done: 0 }); });
  qRender();
  pump();
};
window.onbeforeunload = e => { if (busy) { e.preventDefault(); e.returnValue = ''; } };

// ---- library
function renderLib() {
  const l = st.library || {}, sc = !!l.scanning, seen = +l.files_seen || 0, tot = +l.files_total || 0, lb = $('lib-bar');
  tx('lib-state', t(sc ? 'lib_scan' : 'lib_idle'));
  tx('lib-info', sc ? (tot ? t('lib_prog', num(seen), num(tot)) : t('lib_seen', num(seen)))
    : l.tracks != null ? t('lib_tracks', num(l.tracks)) : '');
  lb.hidden = !sc;
  lb.classList.toggle('ind', !tot);   // the total is unknown at the start of a scan
  lb.firstChild.style.width = tot ? Math.min(100, seen * 100 / tot) + '%' : '';
  $('lib-quick').disabled = $('lib-full').disabled = sc || online !== true;
}
async function rescan(full) {
  try {
    await api('POST', '/api/library/rescan', { json: { full } });
    st.library = { scanning: true, files_seen: 0, files_total: 0 };
    renderLib();
    setTimeout(poll, 300);
  } catch (e) { fail(e); }
}
$('lib-quick').onclick = () => rescan(false);
$('lib-full').onclick = () => rescan(true);

// ---- equalizer
let eqInfo = {}, eqList = [], eqParsed = null, eqT = 0, eqSeq = 0;
/* eq-math: AutoEQ parser and RBJ cookbook biquads (tests extract the code between the markers) */
const EQT = { PK: 'PK', PEQ: 'PK', LSC: 'LS', LS: 'LS', HSC: 'HS', HS: 'HS', LP: 'LP', LPQ: 'LP', HP: 'HP', HPQ: 'HP' };
function parseEq(text) {
  const r = { pre: 0, bands: [], bad: 0 };
  String(text || '').split(/\r?\n/).forEach(raw => {
    const ln = raw.trim().replace(/,/g, '.'), pre = /^preamp\s*:\s*([-+]?\d*\.?\d+)/i.exec(ln);
    const m = /^filter\s*\d*\s*:\s*(on|off)\s+([a-z]+)(.*)$/i.exec(ln), ty = m && EQT[m[2].toUpperCase()];
    const val = k => {
      const x = m && new RegExp('\\b' + k + '\\s+([-+]?\\d*\\.?\\d+)', 'i').exec(m[3]);
      return x ? +x[1] : NaN;
    };
    const fc = val('Fc'), g = val('Gain'), q = val('Q');
    if (!ln || /^[#;]/.test(ln)) return;
    if (pre) r.pre = +pre[1];
    else if (!ty || !(fc > 0 && fc < FS / 2)) r.bad++;
    else r.bands.push({ on: /^on$/i.test(m[1]), ty, fc, g: isFinite(g) ? g : 0, q: q > 0 ? q : Math.SQRT1_2 });
  });
  return r;
}
// Normalized coefficients [b0, b1, b2, 1, a1, a2] from the RBJ Audio EQ Cookbook.
function coef(b, fs) {
  const A = Math.pow(10, b.g / 40), w = 2 * Math.PI * b.fc / fs, c = Math.cos(w), al = Math.sin(w) / (2 * b.q);
  const s = 2 * Math.sqrt(A) * al, P = A + 1, M = A - 1;
  let k = [(1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + al, -2 * c, 1 - al];   // HP
  if (b.ty === 'LP') k = [(1 - c) / 2, 1 - c, (1 - c) / 2, 1 + al, -2 * c, 1 - al];
  if (b.ty === 'PK') k = [1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A];
  if (b.ty === 'LS') {
    k = [A * (P - M * c + s), 2 * A * (M - P * c), A * (P - M * c - s), P + M * c + s, -2 * (M + P * c), P + M * c - s];
  }
  if (b.ty === 'HS') {
    k = [A * (P + M * c + s), -2 * A * (M + P * c), A * (P + M * c - s), P - M * c + s, 2 * (M - P * c), P - M * c - s];
  }
  return k.map(v => v / k[3]);
}
// |H(e^jw)| in dB at frequency f, in the cookbook's sin^2(w/2) form (no cancellation near DC).
function magDb(k, f, fs) {
  const p = Math.pow(Math.sin(Math.PI * f / fs), 2), sq = x => x * x;
  const nu = sq(k[0] + k[1] + k[2]) - 4 * (k[0] * k[1] + 4 * k[0] * k[2] + k[1] * k[2]) * p + 16 * k[0] * k[2] * p * p;
  const de = sq(1 + k[4] + k[5]) - 4 * (k[4] + 4 * k[5] + k[4] * k[5]) * p + 16 * k[5] * p * p;
  return 10 * Math.log10(Math.max(nu, 1e-30) / Math.max(de, 1e-30));
}
/* eq-math end */
async function eqLoad() {
  const seq = ++eqSeq;
  try {
    const r = await api('GET', '/api/eq');
    if (seq !== eqSeq) return;
    eqInfo = r;
    eqRender();
    if (!$('eq-text').value && r.source === 'file' && r.active) await eqShow(r.active);   // show its curve at once
  } catch (e) { fail(e); }
}
async function eqShow(n) {
  $('eq-text').value = await api('GET', '/api/eq/preset', { q: { name: n }, text: true });
  $('eq-name').value = n;
  eqPreview();
}
// The selection stays when the EQ is off (GET /api/eq "active" + "enabled"); files first, then the built-in presets.
function eqRender() {
  const q = eqInfo, act = q.active || '', on = !!q.enabled;
  tx('eq-state', on && act ? t('eq_on', act) : act ? t('eq_offn', act) : t('eq_offs'));
  $('eq-off').hidden = !on;
  $('eq-onb').hidden = on || !act;
  const files = (q.presets || []).slice().sort(coll.compare).map(n => ({ n, src: 'file' }));
  eqList = files.concat((q.builtin || []).map(n => ({ n, src: 'builtin' })));
  $('eq-none').hidden = files.length > 0;
  $('eq-list').innerHTML = eqList.map((p, i) => {
    const cur = p.n === act && p.src === q.source, e = esc(p.n), f = p.src === 'file';
    return `<li><${f ? `button class="li-main" data-act="show" data-i="${i}"` : 'div class="li-main"'}>` +
      `${ico(cur ? 'check' : 'eq', cur && 'good')}<span class="nm" title="${e}">${e}</span>` +
      `${f ? '</button>' : `<span class="meta">${et('eq_bi')}</span></div>`}<span class="act">` +
      (cur && on ? '' : `<button class="btn sm" data-act="use" data-i="${i}">${et('eq_use')}</button>`) +
      (f ? ibtn('del', i, 'trash', et('delete'), e, 'bad') : '') + '</span></li>';
  }).join('');
}
// PUT /api/eq: {active: name, source} selects and turns on, {active: ''} turns off, {enabled: true} turns back on.
async function eqPut(body) {
  const r = await api('PUT', '/api/eq', { json: body });
  Object.assign(eqInfo, { active: r.active, source: r.source, enabled: r.enabled });
  eqRender();
}
$('eq-list').onclick = async ev => {
  const b = ev.target.closest('[data-act]'), p = b && eqList[+b.dataset.i];
  if (!p) return;
  try {
    if (b.dataset.act === 'use') {
      await eqPut({ active: p.n, source: p.src });
    } else if (b.dataset.act === 'del') {
      if (!(await ask(t('del_q', p.n), { ok: t('delete'), danger: true }))) return;
      await api('DELETE', '/api/eq/preset', { q: { name: p.n } });
      eqLoad();
    } else {
      await eqShow(p.n);
      return $('eq-ed').scrollIntoView({ behavior: 'smooth' });
    }
    ok('done');
  } catch (e) { fail(e); }
};
$('eq-off').onclick = () => eqPut({ active: '' }).catch(fail);
$('eq-onb').onclick = () => eqPut({ enabled: true }).catch(fail);
function eqPreview() {
  const raw = $('eq-text').value.trim(), p = eqParsed = parseEq(raw), n = p.bands.length;
  const sum = n ? t('eq_sum', dB(p.pre), n) : raw ? t('eq_nofilt') : '';
  tx('eq-sum', sum);
  $('eq-cv').setAttribute('aria-label', t('eq_curve') + (sum ? ': ' + sum : ''));
  drawEq();
}
function drawEq() {
  const cv = $('eq-cv'), W = cv.clientWidth, H = cv.clientHeight, dpr = window.devicePixelRatio || 1;
  if (view !== 'eq' || !W) return;
  const c = cv.getContext('2d'), cs = getComputedStyle(document.body), col = n => cs.getPropertyValue(n).trim();
  const ks = (eqParsed ? eqParsed.bands : []).slice(0, EQ_MAX).filter(b => b.on).map(b => coef(b, FS));
  const X = 36, Y = 10, pw = W - X - 10, ph = H - Y - 22, N = Math.round(pw), ys = [];
  const line = (x0, y0, x1, y1, color) => {
    c.strokeStyle = col(color);
    c.beginPath();
    c.moveTo(x0, y0);
    c.lineTo(x1, y1);
    c.stroke();
  };
  for (let i = 0; i <= N; i++) ys.push(ks.reduce((s, k) => s + magDb(k, 20 * Math.pow(1000, i / N), FS), 0));
  const rng = Math.min(30, Math.max(6, Math.ceil(ys.reduce((m, d) => Math.max(m, Math.abs(d)), 0) / 3) * 3));
  const fy = d => Y + ph / 2 - Math.max(-rng, Math.min(rng, d)) / rng * ph / 2;
  cv.width = Math.round(W * dpr);
  cv.height = Math.round(H * dpr);
  c.setTransform(dpr, 0, 0, dpr, 0, 0);
  c.font = '11px ' + col('--font');
  c.fillStyle = col('--dim');
  c.textAlign = 'right';
  c.textBaseline = 'middle';
  for (let d = -rng; d <= rng; d += rng / 3) {
    line(X, Math.round(fy(d)) + 0.5, W - 10, Math.round(fy(d)) + 0.5, d ? '--line' : '--dim');
    c.fillText((d > 0 ? '+' : d < 0 ? '−' : '') + Math.abs(d), X - 6, fy(d));
  }
  c.textBaseline = 'top';
  [20, 50, 100, 200, 500, 1e3, 2e3, 5e3, 1e4, 2e4].forEach(f => {
    const x = Math.round(X + pw * Math.log10(f / 20) / 3) + 0.5;
    line(x, Y, x, Y + ph, '--line');
    c.textAlign = f === 20 ? 'left' : f === 2e4 ? 'right' : 'center';
    if (pw > 360 || String(f)[0] !== '5') c.fillText(f >= 1e3 ? f / 1e3 + 'k' : String(f), x, Y + ph + 6);   // phone: fewer
  });
  if (!ks.length) return;
  c.beginPath();
  ys.forEach((d, i) => c.lineTo(X + pw * i / N, fy(d)));
  c.strokeStyle = c.fillStyle = col('--ac');
  c.lineWidth = 2;
  c.stroke();
  c.lineTo(X + pw, fy(0));
  c.lineTo(X, fy(0));
  c.globalAlpha = 0.14;
  c.fill();
  c.globalAlpha = 1;
}
$('eq-text').oninput = () => { clearTimeout(eqT); eqT = setTimeout(eqPreview, 150); };
$('eq-open').onclick = () => $('eq-file').click();
$('eq-file').onchange = async e => {
  const f = e.target.files[0];
  e.target.value = '';
  if (f && f.size > 65536) toast(t('eq_big'), 'err');
  else if (f) {
    try {
      $('eq-text').value = await readAs(f, true);
      $('eq-name').value = f.name.replace(/( ?ParametricEQ)?\.txt$/i, '').slice(0, 47);
      eqPreview();
    } catch (x) { fail(x); }
  }
};
$('eq-save').onclick = async () => {
  const nm = $('eq-name'), name = nm.value.trim(), txt = $('eq-text').value, n = parseEq(txt).bands.length;
  const bad = !validName(name) || name.length > 47;
  nm.setAttribute('aria-invalid', bad);
  if (bad) { nm.focus(); return badName(); }
  if (!n) { toast(t('eq_nofilt'), 'err'); return; }
  try {
    const r = await api('PUT', '/api/eq/preset', { q: { name }, body: txt.replace(/(\d),(\d)/g, '$1.$2') });
    toast(t('eq_saved', r.bands != null ? r.bands : Math.min(n, EQ_MAX)), 'ok');
    eqLoad();
  } catch (e) { fail(e); }
};
let rsT = 0;
window.onresize = () => { clearTimeout(rsT); rsT = setTimeout(drawEq, 100); };
const mq = window.matchMedia('(prefers-color-scheme: dark)');
if (mq.addEventListener) mq.addEventListener('change', drawEq); else if (mq.addListener) mq.addListener(drawEq);

// ---- settings: a form built from GET /api/settings; PUT sends only changed keys
let setOrig = null;
const MK = {};
META.forEach(m => { MK[m[0]] = m; });
const meta = k => MK[k];
const label = k => (meta(k) ? L(meta(k).slice(3)) : k);
const setCtl = () => Array.from($('set-body').querySelectorAll('[data-k]'));
function setField(k, v, i) {
  const m = meta(k), id = 'sk' + i, opts = m && m[2] === 'e' && m[5].split(','), g = m ? m[1] : 'adv';
  const lab = `<label for="${id}" ${m ? `title="${esc(k)}">${esc(label(k))}` : `>${esc(k)}`}</label>`;
  const at = `id="${id}" data-k="${esc(k)}"`;
  let c, ty = m ? m[2] : /^(true|false|on|off|yes|no)$/i.test(v) ? 'b' : 's';
  if (!m && /(pass|password|token|secret)$/i.test(k)) ty = 'p';
  // A value the form does not understand gets a text field, so nothing is lost on save.
  const odd = (ty === 'b' && v && !boolPair(v)) || (ty === 'n' && !/^-?\d+(\.\d+)?$/.test(v));
  if (odd || (opts && opts.indexOf(v) < 0)) ty = 's';
  if (ty === 'b') {
    const on = !!v && boolRepr(true, v) === v.toLowerCase();
    return [g, `<div class="sw">${lab}<input type="checkbox" role="switch" ${at}${on ? ' checked' : ''}></div>`];
  }
  if (ty === 'e') {
    const opt = o => `<option value="${o}"${o === v ? ' selected' : ''}>${et(o)}</option>`;
    c = `<select ${at}>${opts.map(opt).join('')}</select>`;
  } else if (ty === 'n') {
    const r = m[5].split(':');
    c = `<div class="num"><input type="number" inputmode="decimal" ${at} min="${r[0]}" max="${r[1]}" step="${r[2]}" ` +
      `value="${esc(v)}"><span>${et(r[3])}</span></div>`;
  } else {
    const pw = ty === 'p' ? ` autocomplete="new-password" placeholder="${et('pass_ph')}"` : ' autocomplete="off"';
    c = `<input type="${ty === 'p' ? 'password' : 'text'}"${pw} spellcheck="false" ${at} value="${esc(v)}">`;
  }
  return [g, `<div class="field">${lab}${c}</div>`];
}
function setRender() {
  const gr = {}, d = $('set-body').querySelector('details'), open = d && d.open ? ' open' : '';
  if (!setOrig) return;
  Object.keys(setOrig).filter(k => HIDE.indexOf(k) < 0).forEach((k, i) => {
    const f = setField(k, String(setOrig[k] == null ? '' : setOrig[k]), i);
    (gr[f[0]] = gr[f[0]] || []).push(f[1]);
  });
  $('set-body').innerHTML = GROUPS.filter(g => gr[g])
    .map(g => `<fieldset><legend>${et('g_' + g)}</legend>${gr[g].join('')}</fieldset>`).join('') +
    (gr.adv ? `<details class="card adv"${open}><summary>${et('g_adv')}</summary>${gr.adv.join('')}</details>` : '');
  setDirty();
}
function isChg(el) {
  if (el.type === 'checkbox') return el.checked !== el.defaultChecked;
  if (el.tagName === 'SELECT') return !Array.from(el.options).some(o => o.defaultSelected && o.value === el.value);
  return el.value !== el.defaultValue;
}
function setChanges() {
  const ch = {};
  setCtl().filter(isChg).forEach(el => {
    const k = el.dataset.k;
    ch[k] = el.type === 'checkbox' ? boolRepr(el.checked, setOrig[k]) : el.value;
  });
  return ch;
}
function setDirty() {
  const n = setCtl().filter(el => {
    const c = isChg(el);
    el.closest('.field,.sw').classList.toggle('chg', c);
    return c;
  }).length;
  tx('set-n', n ? t('set_n', n) : t('set_none'));
  $('set-save').disabled = $('set-reset').disabled = !n;
  return n;
}
async function setLoad() {
  if (setOrig && setDirty()) return;   // keep unsaved edits when coming back to the page
  try { setOrig = await api('GET', '/api/settings'); setRender(); } catch (e) { fail(e); }
}
$('set-form').oninput = $('set-form').onchange = setDirty;
$('set-reset').onclick = setRender;
$('set-form').onsubmit = async ev => {
  const ch = setChanges(), keys = Object.keys(ch);
  ev.preventDefault();
  if (!keys.length) return;
  if (ch.mode && ch.mode !== 'wifi' && !(await ask(t('mode_q'), { ok: t('save') }))) return;   // Wi-Fi goes off
  $('set-save').disabled = true;
  try {
    const rej = (await api('PUT', '/api/settings', { json: ch })).rejected || [];
    toast(rej.length ? t('rejected', rej.map(label).join(', ')) : t('saved'), rej.length ? 'err' : 'ok');
    setOrig = await api('GET', '/api/settings');
    setRender();
  } catch (e) { fail(e); setDirty(); }
};

// ---- scrobbles: Rockbox .scrobbler.log, one tab-separated entry per line
let scrN = null, scrSeq = 0;
async function scrLoad() {
  const seq = ++scrSeq;
  try {
    const txt = await api('GET', '/api/scrobbles', { text: true, timeout: 20000 });
    if (seq !== scrSeq) return;
    scrN = txt.split(/\r?\n/).filter(l => l.split('\t').length >= 7 && l[0] !== '#').length;
    scrRender();
  } catch (e) { fail(e); }
}
function scrRender() {
  if (scrN == null) return;
  tx('scr-state', scrN ? t('scr_n', num(scrN)) : t('scr_empty'));
  $('scr-clr').disabled = !scrN;
}
$('scr-clr').onclick = async () => {
  if (!(await ask(t('scr_clr_q'), { ok: t('scr_clr'), danger: true }))) return;
  try { await api('DELETE', '/api/scrobbles'); ok('done'); scrLoad(); } catch (e) { fail(e); }
};

// ---- system, OTA update, reboot
let sysInfo = null, otaFile = null;
async function sysLoad() {
  try { sysInfo = await api('GET', '/api/system'); sysRender(); } catch (e) { fail(e); }
}
function sysRender() {
  const s = sysInfo, b = v => v != null && bytes(v), w = st.wifi || {};
  if (!s) return;
  tx('sys-fw', t('sys_fw', s.firmware || '—'));
  const wf = w.state === 'ap' ? t('wifi_ap', w.ssid, w.clients || 0) : w.state === 'sta' ? t('wifi_sta', w.ssid) : '';
  const rows = [['sys_board', s.board], ['sys_dac', s.dac], ['sys_idf', s.idf], ['sys_ram', b(s.free_internal)],
    ['sys_psram', b(s.free_psram)], ['sys_up', s.uptime_s != null && dur(s.uptime_s)], ['sys_wifi', wf],
    ['sys_addr', w.address]];
  $('sys-dl').innerHTML = rows.filter(r => r[1]).map(r => `<dt>${et(r[0])}</dt><dd>${esc(r[1])}</dd>`).join('');
}
// Wait for the player after an OTA (prev = old firmware) or a reboot (prev = null).
async function waitBack(prev) {
  const t0 = Date.now();
  rebooting = true;
  for (await sleep(4000); Date.now() - t0 < 120000; await sleep(2000)) {
    try { sysInfo = await api('GET', '/api/system', { timeout: 3000 }); } catch (_) { continue; }
    const same = prev != null && sysInfo.firmware === prev;
    setOnline(true);
    rebooting = false;
    sendTime();   // the clock starts at 1970 again after the restart
    sysRender();
    toast(prev == null ? t('back') : same ? t('ota_same', prev) : t('ota_ok', sysInfo.firmware), same ? 'err' : 'ok');
    fails = 0;
    return poll();
  }
  rebooting = false;
}
$('ota-pick').onclick = () => $('ota-in').click();
$('ota-in').onchange = async e => {
  const f = e.target.files[0];
  let good = false;
  e.target.value = '';
  otaFile = null;
  if (!f) return;
  try {   // ESP32 app images start with the magic byte 0xE9
    good = f.size > 1024 && new Uint8Array(await readAs(f.slice(0, 1)))[0] === 0xE9;
  } catch (_) { /* unreadable */ }
  tx('ota-file', f.name + ' · ' + bytes(f.size) + (good ? '' : ' · ' + t('ota_bad')));
  $('ota-file').className = good ? 'dim' : 'err-t';
  if (good) otaFile = f;
  $('ota-go').disabled = !good;
};
$('ota-go').onclick = async () => {
  const f = otaFile, t0 = performance.now(), prev = sysInfo ? sysInfo.firmware : '';
  if (!f || !(await ask(t('ota_q', f.name, bytes(f.size)), { ok: t('ota_go') }))) return;
  $('ota-go').disabled = $('ota-pick').disabled = true;
  $('ota-prog').hidden = false;
  busy++;
  try {
    await send('/api/ota', f, (l, n) => {
      bar('ota-bar', l * 100 / n);
      tx('ota-st', t('ota_up', Math.floor(l * 100 / n), bytes(l * 1000 / Math.max(1, performance.now() - t0))));
    }).p;
    otaFile = null;
    tx('ota-file', '');
    tx('ota-st', t('rebooting'));
  } catch (e) { tx('ota-st', e.message); fail(e); }
  busy--;
  $('ota-pick').disabled = false;
  $('ota-go').disabled = !otaFile;
  if (otaFile) return;
  await waitBack(prev);
  $('ota-prog').hidden = true;
};
$('sys-reboot').onclick = async () => {
  if (!(await ask(t('reboot_q'), { ok: t('reboot'), danger: true }))) return;
  try { await api('POST', '/api/reboot'); waitBack(null); } catch (e) { fail(e); }
};

// ---- router (#view or #files:/path) and language
const ENTER = {
  now: renderNow, files: a => loadFiles(a || fPath), lib: renderLib, eq: () => { eqLoad(); eqPreview(); },
  set: setLoad, scr: scrLoad, sys: sysLoad,
};
function route() {
  const h = location.hash.slice(1), i = h.indexOf(':'), name = i < 0 ? h : h.slice(0, i);
  const v = ENTER[name] ? name : 'now';
  let arg = '';
  try { arg = i < 0 ? '' : decodeURIComponent(h.slice(i + 1)); } catch (_) { /* bad escape: open the last folder */ }
  view = v;
  window.scrollTo(0, 0);
  Object.keys(ENTER).forEach(k => { $('v-' + k).hidden = k !== v; });
  $$('.tabs a').forEach(a => {
    if (a.dataset.view !== v) return a.removeAttribute('aria-current');
    a.setAttribute('aria-current', 'page');
    if (a.scrollIntoView) a.scrollIntoView({ block: 'nearest', inline: 'nearest' });
  });
  ENTER[v](arg);
}
function applyLang() {
  const b = $('lang');
  document.documentElement.lang = lang;
  $$('[data-t]').forEach(el => { el.textContent = t(el.dataset.t); });
  $$('[data-ta]').forEach(el => el.dataset.ta.split(',').forEach(p => {
    const kv = p.split(':');
    el.setAttribute(kv[0], t(kv[1]));
  }));
  b.textContent = lang === 'en' ? 'RU' : 'EN';
  b.setAttribute('aria-label', t('lang'));
  if (online != null) setOnline(online);
}
$('lang').onclick = () => {
  lang = lang === 'en' ? 'ru' : 'en';
  try { localStorage.setItem('lang', lang); } catch (_) { /* storage blocked */ }
  applyLang();
  [renderNow, renderLib, renderFiles, qRender, eqRender, eqPreview, scrRender, sysRender].forEach(f => f());
  if (!setDirty()) setRender();   // unsaved settings edits stay as they are
};

$$('[data-ico]').forEach(el => { el.outerHTML = ico(el.dataset.ico); });
applyLang();
window.onhashchange = route;
route();
poll();
