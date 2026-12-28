// The Download page's installer: picks a reader and a firmware, and runs flasher.js on them.
// The readers and the files this site hosts for them come from build_site.py (#flash-devices).
import { Flasher, STEPS, checkImage, requestPort } from './flasher.js';

const root = document.querySelector('.installer');
const $ = (s) => root.querySelector(s);
const devices = JSON.parse(document.getElementById('flash-devices').textContent);
const select = $('select'), install = $('.install'), file = $('input[type=file]'), fileNote = $('.file-note');
const list = $('.steps'), status = $('.flash-status'), after = $('.after'), hosted = $('input[value=hosted]'), own = $('input[value=own]');
const mb = (n) => (n / 1048576).toFixed(1) + ' MB';
let custom = null, checking = 0, busy = false;

for (const d of devices) select.add(new Option(d.name, d.id, d === devices[0], d === devices[0]));
const device = () => devices.find((d) => d.id === select.value);

const usable = typeof navigator.serial?.requestPort === 'function';
if (!usable) {
  $('.unsupported').hidden = false;
  if (!isSecureContext) {
    const url = new URL(location.href); url.protocol = 'https:';
    $('.unsupported p:last-child').innerHTML = 'Browsers only allow USB access on a secure page. <a>Open this page over HTTPS</a>.';
    $('.unsupported a').href = url;
  }
}

function update() {
  const d = device();
  $('.hosted-size').textContent = `${mb(d.size)}, for the ${d.name}`;
  $('.writes').textContent = {
    ota: "This writes the reader's spare firmware slot and then switches to it.",
    full: `This replaces the ${d.name}'s bootloader and partition table as well as its firmware.`,
    app: 'This writes only the app partition. The bootloader and the recovery image stay as they are.',
  }[d.method];
  const before = $('.before'); before.textContent = d.before || ''; before.hidden = !d.before;
  install.disabled = !usable || busy || (own.checked && !custom);
  install.textContent = own.checked ? 'Install your file over USB' : 'Install over USB';
  for (const el of [select, file, hosted, own]) el.disabled = busy;
}

function say(text, kind = '') { status.textContent = text; status.className = `flash-status ${kind}`; }
function clear() { list.hidden = after.hidden = true; say(''); }

async function readFile() {
  const picked = file.files[0], token = ++checking;
  custom = null;
  if (!picked) { fileNote.textContent = ''; update(); return; }
  fileNote.textContent = `Checking ${picked.name}…`; update();
  let note;
  try {
    const bytes = new Uint8Array(await picked.arrayBuffer());
    await checkImage(bytes, device().chip);
    if (token !== checking) return;
    custom = bytes; note = `${picked.name}, ${mb(bytes.length)}. Make sure it was built for the ${device().name}.`;
  } catch (e) { note = `${picked.name}: ${e.message}`; }
  if (token !== checking) return;
  fileNote.textContent = note; update();
}

select.onchange = () => { clear(); update(); readFile(); };
hosted.onchange = own.onchange = () => { clear(); update(); };
file.onchange = () => { clear(); own.checked = true; readFile(); };

async function download(url, what) {
  const r = await fetch(url);
  if (!r.ok) throw new Error(`Could not download the ${what} (${r.status}). Reload the page and try again.`);
  return new Uint8Array(await r.arrayBuffer());
}

install.onclick = async () => {
  const d = device(), bytes = own.checked ? custom : null;
  clear();
  let port;
  try { port = await requestPort(d); }   // first: the picker needs the click
  catch (e) { say(e.name === 'NotFoundError' ? 'No reader was chosen. If yours was not listed, see below.' : `The browser could not open USB: ${e.message}`, 'bad'); return; }

  busy = true; update();
  const rows = STEPS[d.method].map((name) => { const li = document.createElement('li'); li.textContent = name; return li; });
  list.replaceChildren(...rows); list.hidden = false;
  let at = -1;
  const mark = (state) => { if (rows[at]) rows[at].className = state; };
  try {
    say('Downloading…');
    const images = { firmware: bytes || await download(d.firmware, 'firmware') };
    if (d.method === 'full') for (const f of ['bootloader', 'partitions', 'otadata']) images[f] = await download(d[f], f);
    say('Keep the cable connected and this page open.');
    await new Flasher(port, d, {
      onStep: (n) => { mark('done'); at = n; mark('now'); },
      onProgress: (p) => { rows[at].style.setProperty('--done', `${Math.round(p * 100)}%`); rows[at].dataset.done = `${Math.round(p * 100)}%`; },
    }).run(images);
    mark('done');
    say('Installed.', 'good');
    $('.after-text').textContent = d.after; after.hidden = false;
  } catch (e) {
    mark('bad');
    console.error(e);
    say(`Not finished: ${e.message}`, 'bad');
  }
  busy = false; update();
};

addEventListener('beforeunload', (e) => { if (busy) e.preventDefault(); });
update();
if (own.checked || file.files.length) readFile();   // a reload can restore the form
