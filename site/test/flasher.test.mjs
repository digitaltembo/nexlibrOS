// node --test site/test/flasher.test.mjs [with APP_IMAGE=path/to/firmware.bin to check a real build]
// Runs the flasher against a fake chip: a 16 MB array behind the esptool-js calls it makes.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';
import test from 'node:test';

import { Flasher, STEPS, activeEntry, checkImage, parseTable, planSwitch, sequenceCrc } from '../src/flasher.js';
import { md5 } from '../src/md5.js';

const nodeMd5 = (bytes) => createHash('md5').update(bytes).digest('hex');
const S3 = 9, C3 = 5;

function image({ chip = S3, size = 5000 } = {}) {
  const segmentEnd = 32 + size, checksumEnd = (Math.floor(segmentEnd / 16) + 1) * 16;
  const out = Buffer.alloc(checksumEnd + 32);
  out[0] = 0xe9; out[1] = 1; out[12] = chip; out[23] = 1;
  out.writeUInt32LE(size, 28);
  let checksum = 0xef;
  for (let i = 32; i < segmentEnd; i++) { out[i] = i * 7; checksum ^= out[i]; }
  out[checksumEnd - 1] = checksum;
  createHash('sha256').update(out.subarray(0, checksumEnd)).digest().copy(out, checksumEnd);
  return new Uint8Array(out);
}

function table(entries) {
  const out = Buffer.alloc(0xc00, 0xff);
  entries.forEach(([kind, subtype, offset, size], i) => {
    out.fill(0, i * 32, i * 32 + 32);
    out.set([0xaa, 0x50, kind, subtype], i * 32);
    out.writeUInt32LE(offset, i * 32 + 4); out.writeUInt32LE(size, i * 32 + 8);
  });
  out.set([0xeb, 0xeb], entries.length * 32);
  return new Uint8Array(out);
}
const STOCK_X4PRO = table([[1, 2, 0x9000, 0x5000], [1, 0, 0xe000, 0x2000], [0, 0x10, 0x10000, 0x7e0000], [0, 0x11, 0x7f0000, 0x7e0000]]);
const OURS = table([[1, 2, 0x9000, 0x5000], [1, 0, 0xe000, 0x2000], [0, 0x10, 0x10000, 0x640000], [0, 0x11, 0x650000, 0x640000]]);
const PICCO = table([[1, 2, 0x9000, 0xc000], [1, 0, 0x15000, 0x2000], [0, 0, 0x20000, 0xc0000], [0, 0x10, 0xe0000, 0xe70000]]);

function otadata(...sequences) {
  const out = Buffer.alloc(0x2000, 0xff);
  sequences.forEach((seq, sector) => {
    if (seq === null) return;
    out.writeUInt32LE(seq, sector * 0x1000); out.writeUInt32LE(2, sector * 0x1000 + 0x18);
    out.writeUInt32LE(sequenceCrc(seq), sector * 0x1000 + 0x1c);
  });
  return new Uint8Array(out);
}

class FakeChip extends Flasher {
  constructor(device, contents, options = {}) {
    super(null, { name: 'Test reader', chip: 'ESP32-S3', ...device }, options);
    this.flash = new Uint8Array(0x1000000).fill(0xff);
    for (const [at, data] of contents) this.flash.set(data, at);
    this.written = []; this.closed = [];
    this.damage = options.damage;
  }
  async connect() {
    const replies = [];
    this.loader = {
      ESP_READ_FLASH: 0xd2,
      checkCommand: async (_, op, args) => {
        const [addr, size, packet] = new Uint32Array(args.slice().buffer);
        for (let at = 0; at < size; at += packet) replies.push(this.flash.slice(addr + at, addr + Math.min(size, at + packet)));
        replies.push(new Uint8Array(Buffer.from(nodeMd5(this.flash.subarray(addr, addr + size)), 'hex')));
      },
      transport: { read: async () => replies.shift(), write: async () => {} },
      writeFlash: async ({ fileArray, calculateMD5Hash, reportProgress }) => {
        for (const [i, { address, data }] of fileArray.entries()) {
          this.flash.set(data, address); this.written.push([address, data.length]);
          if (this.damage) this.flash[address] ^= 1;
          reportProgress(i, 1, 2); reportProgress(i, 2, 2);
          if (calculateMD5Hash(data) !== nodeMd5(this.flash.subarray(address, address + data.length))) throw new Error('MD5 mismatch');
        }
      },
    };
  }
  async disconnect({ reset = false } = {}) { if (this.loader) this.closed.push(reset); this.loader = null; }
}

test('md5: the RFC 1321 vectors, and every padding length', () => {
  assert.equal(md5(new Uint8Array()), 'd41d8cd98f00b204e9800998ecf8427e');
  assert.equal(md5(new TextEncoder().encode('message digest')), 'f96b697d7cb7938d525a2f31aaf161d0');
  for (let n = 0; n < 200; n++) { const b = Uint8Array.from({ length: n }, (_, i) => i * 31 + n); assert.equal(md5(b), nodeMd5(b)); }
});

test('images: accepts a good one, and refuses damaged, foreign and merged ones', async () => {
  await checkImage(image(), 'ESP32-S3');
  await assert.rejects(checkImage(image({ chip: C3 }), 'ESP32-S3'), /ESP32-C3/);
  await assert.rejects(checkImage(image().slice(0, -40), 'ESP32-S3'), /damaged|cut short/);
  await assert.rejects(checkImage(new TextEncoder().encode('<!doctype html><title>404 not found</title>'), 'ESP32-S3'), /not an ESP32/);
  const flipped = image(); flipped[100] ^= 1;
  await assert.rejects(checkImage(flipped, 'ESP32-S3'), /checksum/);
  const huge = image(); huge.set([0xff, 0xff, 0xff, 0xff], 28);
  await assert.rejects(checkImage(huge, 'ESP32-S3'), /cut short/);
  const merged = new Uint8Array(0x20000); merged.set(image()); merged.set(OURS, 0x8000);
  await assert.rejects(checkImage(merged, 'ESP32-S3'), /merged/);
  if (process.env.APP_IMAGE) await checkImage(new Uint8Array(readFileSync(process.env.APP_IMAGE)), 'ESP32-S3');
});

test('otadata: picks the spare slot and keeps the current entry', () => {
  const plan = (...sequences) => { const { slot, sequence, sector } = planSwitch(otadata(...sequences)); return { slot, sequence, sector }; };
  assert.equal(sequenceCrc(1), 0x4743989a);   // the entry in Arduino's boot_app0.bin
  assert.deepEqual(plan(), { slot: 1, sequence: 2, sector: 0 });
  assert.deepEqual(plan(1), { slot: 1, sequence: 2, sector: 1 });
  assert.deepEqual(plan(1, 2), { slot: 0, sequence: 3, sector: 0 });
  assert.deepEqual(plan(3, 2), { slot: 1, sequence: 4, sector: 1 });
  const invalid = otadata(1, 2); invalid[0x1018] = 3;   // slot 1 was rolled back
  assert.deepEqual(activeEntry(invalid), { sequence: 1, sector: 0 });
});

test('ota: writes the spare slot and one otadata sector, then does not reset', async () => {
  for (const [sequences, slotAt, sectorAt] of [[[1], 0x7f0000, 0xf000], [[1, 2], 0x10000, 0xe000], [[], 0x7f0000, 0xe000]]) {
    const steps = [], progress = [];
    const chip = new FakeChip({ method: 'ota' }, [[0x8000, STOCK_X4PRO], [0xe000, otadata(...sequences)]], { onStep: (n) => steps.push(n), onProgress: (p) => progress.push(p) });
    const firmware = image();
    await chip.run({ firmware });
    assert.deepEqual(chip.written, [[slotAt, firmware.length], [sectorAt, 0x1000]]);
    assert.deepEqual(steps, STEPS.ota.map((_, i) => i));
    assert.deepEqual(chip.closed, [false]);
    assert.equal(progress.at(-1), 1);
  }
});

test('full: writes the boot region and slot 0, never NVS, then resets', async () => {
  const chip = new FakeChip({ method: 'full' }, []);
  const firmware = image(), bootloader = image({ size: 300 });
  await chip.run({ firmware, bootloader, partitions: OURS, otadata: otadata(1) });
  assert.deepEqual(chip.written.map(([at]) => at), [0, 0x8000, 0xe000, 0x10000]);
  assert.ok(chip.flash.subarray(0x9000, 0xe000).every((b) => b === 0xff));
  assert.deepEqual(chip.closed, [true]);
  const foreign = new FakeChip({ method: 'full' }, []);
  await assert.rejects(foreign.run({ firmware, bootloader: image({ chip: C3 }), partitions: OURS, otadata: otadata(1) }), /bootloader/);
  assert.deepEqual(foreign.written, []);
});

test('app: writes only the app partition, not the Picco recovery image', async () => {
  for (const sequences of [[], [1], [1, 2]]) {
    const chip = new FakeChip({ method: 'app' }, [[0x8000, PICCO], [0x15000, otadata(...sequences)]]);
    await chip.run({ firmware: image() });
    assert.deepEqual(chip.written.map(([at]) => at), [0xe0000]);
  }
});

test('refuses unsafe or unfit layouts before writing', async () => {
  const layouts = { 'no ota': table([[0, 0, 0x10000, 0x100000]]), 'in the bootloader': table([[1, 0, 0xe000, 0x2000], [0, 0x10, 0, 0x640000], [0, 0x11, 0x650000, 0x640000]]),
    'past the end': table([[1, 0, 0xe000, 0x2000], [0, 0x10, 0x10000, 0xffffffff], [0, 0x11, 0x650000, 0x640000]]),
    'too small': table([[1, 0, 0xe000, 0x2000], [0, 0x10, 0x10000, 0x1000], [0, 0x11, 0x20000, 0x1000]]), blank: new Uint8Array() };
  for (const [name, layout] of Object.entries(layouts)) {
    const chip = new FakeChip({ method: 'ota' }, [[0x8000, layout]]);
    await assert.rejects(chip.run({ firmware: image() }), undefined, name);
    assert.deepEqual(chip.written, [], name);
    assert.deepEqual(chip.closed, [false], name);
  }
});

test('a bad write fails, and leaves the old firmware selected', async () => {
  const chip = new FakeChip({ method: 'ota' }, [[0x8000, STOCK_X4PRO], [0xe000, otadata(1)]], { damage: true });
  await assert.rejects(chip.run({ firmware: image() }), /MD5/);
  assert.deepEqual(activeEntry(chip.flash.subarray(0xe000, 0x10000)), { sequence: 1, sector: 0 });
});

test('the vendored esptool-js has what the flasher calls', async () => {
  const { ESPLoader, Transport } = await import('../vendor/esptool.js');
  for (const f of ['main', 'after', 'checkCommand', 'readReg', 'writeReg', 'writeFlash']) assert.equal(typeof ESPLoader.prototype[f], 'function', f);
  for (const f of ['setDTR', 'setRTS', 'read', 'write', 'disconnect']) assert.equal(typeof Transport.prototype[f], 'function', f);
  assert.equal(parseTable(OURS).length, 4);
});
