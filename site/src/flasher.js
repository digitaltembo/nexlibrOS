// Writes firmware to a reader over Web Serial. Adapted from CrossPoint's web flasher
// (crosspoint-tools src/lib/flasher.js, MIT, itself based on daveallie's xteink-flasher);
// see vendor/LICENSE-crosspoint-tools. esptool-js talks to the chip; this file decides what to
// write where. No DOM here: flash.js is the page.
import { md5, toHex } from './md5.js';

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

const viewOf = (bytes) => new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
const readU16 = (bytes, at) => viewOf(bytes).getUint16(at, true);
const readU32 = (bytes, at) => viewOf(bytes).getUint32(at, true);
const writeU32 = (bytes, at, value) => viewOf(bytes).setUint32(at, value, true);

/** Several 32-bit numbers as little-endian bytes. */
function packU32(...values) {
  const bytes = new Uint8Array(4 * values.length);
  values.forEach((value, i) => writeU32(bytes, 4 * i, value));
  return bytes;
}

// ---- flash layout

const FLASH_SIZE = 16 * 1024 * 1024;
const SECTOR_SIZE = 0x1000;
const BOOTLOADER_OFFSET = 0;
const TABLE_OFFSET = 0x8000;                               // the partition table, one sector
const FIRST_PARTITION_OFFSET = TABLE_OFFSET + SECTOR_SIZE;

// ---- firmware images (ESP-IDF's esp_image_format.h)

const IMAGE_MAGIC = 0xe9;
const IMAGE_HEADER_SIZE = 24;
const IMAGE_SEGMENT_COUNT_AT = 1;
const IMAGE_CHIP_ID_AT = 12;
const IMAGE_HAS_HASH_AT = 23;
const SEGMENT_HEADER_SIZE = 8;
const SEGMENT_LENGTH_AT = 4;
const CHECKSUM_SEED = 0xef;
const SHA256_SIZE = 32;

const CHIP_NAMES = { 0: 'ESP32', 2: 'ESP32-S2', 5: 'ESP32-C3', 9: 'ESP32-S3', 13: 'ESP32-C6', 20: 'ESP32-C61', 32: 'ESP32-S31' };
const ANY_CHIP = 0xffff;

/** Throws unless `image` is one complete, undamaged app image for `chip` (such as 'ESP32-S3'). */
export async function checkImage(image, chip) {
  if (image.length < IMAGE_HEADER_SIZE || image[0] !== IMAGE_MAGIC) {
    throw new Error('This is not an ESP32 firmware image (they start with byte E9).');
  }
  const chipId = readU16(image, IMAGE_CHIP_ID_AT);
  if (chipId !== ANY_CHIP && CHIP_NAMES[chipId] !== chip) {
    throw new Error(`This image is for the ${CHIP_NAMES[chipId] || `chip id ${chipId}`}, but the chosen reader has an ${chip}.`);
  }
  if (startsWithTableEntry(image.subarray(TABLE_OFFSET))) {
    throw new Error('This is a merged full-flash image. Choose the app image instead (firmware.bin, not firmware.factory.bin).');
  }

  const { segmentsEnd, checksum } = readSegments(image);
  // the checksum is the last byte of the 16-byte row after the segments; a SHA-256 may follow
  const checksumEnd = (Math.floor(segmentsEnd / 16) + 1) * 16;
  const hasHash = (image[IMAGE_HAS_HASH_AT] & 1) === 1;
  if (image.length !== checksumEnd + (hasHash ? SHA256_SIZE : 0)) {
    throw new Error('The firmware file is damaged: its size does not match its header.');
  }
  if (image[checksumEnd - 1] !== checksum) {
    throw new Error('The firmware file is damaged: its checksum does not match.');
  }
  if (hasHash) {
    const actual = new Uint8Array(await crypto.subtle.digest('SHA-256', image.subarray(0, checksumEnd)));
    if (toHex(actual) !== toHex(image.subarray(checksumEnd))) {
      throw new Error('The firmware file is damaged: its SHA-256 does not match.');
    }
  }
}

/** Walks the image's segments: where they end, and the XOR of all their bytes. */
function readSegments(image) {
  let position = IMAGE_HEADER_SIZE;
  let checksum = CHECKSUM_SEED;
  for (let i = 0; i < image[IMAGE_SEGMENT_COUNT_AT]; i++) {
    if (position + SEGMENT_HEADER_SIZE > image.length) throw new Error('The firmware file is cut short.');
    const length = readU32(image, position + SEGMENT_LENGTH_AT);
    position += SEGMENT_HEADER_SIZE;
    const segmentEnd = position + length;
    if (segmentEnd > image.length) throw new Error('The firmware file is cut short.');
    for (; position < segmentEnd; position++) checksum ^= image[position];
  }
  return { segmentsEnd: position, checksum };
}

// ---- the partition table: 32-byte entries, ended by a checksum row or erased flash

const ENTRY_SIZE = 32;
const PARTITION_TYPES = [   // the ones used here; `kind` and `subtype` are the entry's bytes 2 and 3
  { type: 'factory', kind: 0, subtype: 0x00 },
  { type: 'ota_0', kind: 0, subtype: 0x10 },
  { type: 'ota_1', kind: 0, subtype: 0x11 },
  { type: 'otadata', kind: 1, subtype: 0x00 },
  { type: 'nvs', kind: 1, subtype: 0x02 },
];

const startsWithTableEntry = (bytes) => bytes[0] === 0xaa && bytes[1] === 0x50;

/** [{type, offset, size}] */
export function parseTable(table) {
  const partitions = [];
  for (let at = 0; at + ENTRY_SIZE <= table.length; at += ENTRY_SIZE) {
    const entry = table.subarray(at, at + ENTRY_SIZE);
    if (!startsWithTableEntry(entry)) break;
    const known = PARTITION_TYPES.find((t) => t.kind === entry[2] && t.subtype === entry[3]);
    partitions.push({ type: known ? known.type : 'other', offset: readU32(entry, 4), size: readU32(entry, 8) });
  }
  return partitions;
}

/** The partition of a type. Throws if it is missing, or lies where nothing may be written. */
export function findPartition(partitions, type) {
  const found = partitions.find((p) => p.type === type);
  if (!found) throw new Error(`The reader's partition table has no ${type} partition.`);
  const end = found.offset + found.size;
  if (found.offset < FIRST_PARTITION_OFFSET || found.offset % SECTOR_SIZE !== 0 || end > FLASH_SIZE) {
    throw new Error(`The reader's ${type} partition is outside the safe part of the flash.`);
  }
  if (type === 'otadata' && found.size < OTADATA_SIZE) {
    throw new Error("The reader's otadata partition is too small.");
  }
  return found;
}

function checkFits(firmware, slot) {
  if (firmware.length > slot.size) {
    throw new Error(`The firmware (${firmware.length} bytes) does not fit in the reader's ${slot.type} partition (${slot.size} bytes).`);
  }
}

// ---- otadata: which app slot the bootloader starts
//
// Two sectors hold one entry each: a sequence number, a state, and a CRC of the sequence number.
// The valid entry with the highest sequence number wins, and starts slot (sequence - 1) % slots.
// With no valid entry, as on a new device, slot 0 starts.

const OTADATA_SIZE = 2 * SECTOR_SIZE;
const SEQUENCE_AT = 0;
const STATE_AT = 0x18;
const CRC_AT = 0x1c;
const ERASED = 0xffffffff;
const STATE_NEW = 0;
const STATE_INVALID = 3;
const STATE_ABORTED = 4;

/** ESP-IDF's crc32_le(UINT32_MAX, sequence). */
export function sequenceCrc(sequence) {
  let crc = 0;
  for (const byte of packU32(sequence)) {
    crc ^= byte;
    for (let bit = 0; bit < 8; bit++) {
      crc = crc & 1 ? (crc >>> 1) ^ 0xedb88320 : crc >>> 1;
    }
  }
  return ~crc >>> 0;
}

/** The entry the bootloader follows, as {sequence, sector}, or null when none is valid. */
export function activeEntry(otadata) {
  const valid = [0, 1].map((sector) => {
    const entry = otadata.subarray(sector * SECTOR_SIZE, (sector + 1) * SECTOR_SIZE);
    return { sector, sequence: readU32(entry, SEQUENCE_AT), state: readU32(entry, STATE_AT), crc: readU32(entry, CRC_AT) };
  }).filter((entry) => entry.sequence !== 0 && entry.sequence !== ERASED
    && entry.state !== STATE_INVALID && entry.state !== STATE_ABORTED
    && entry.crc === sequenceCrc(entry.sequence));
  if (!valid.length) return null;
  const newest = valid.reduce((a, b) => (b.sequence > a.sequence ? b : a));
  return { sequence: newest.sequence, sector: newest.sector };
}

const slotFor = (sequence, slotCount) => (sequence - 1) % slotCount;

/** For a reader with two slots: the spare one, and the otadata sector that will select it. */
export function planSwitch(otadata) {
  const active = activeEntry(otadata);
  // without an entry slot 0 is running, and sequence 2 is the first that selects slot 1
  const sequence = active ? active.sequence + 1 : 2;
  // use the other sector, so that the current entry is still there if this write is interrupted
  const sector = active && active.sector === 0 ? 1 : 0;

  const sectorData = otadata.slice(sector * SECTOR_SIZE, (sector + 1) * SECTOR_SIZE);
  writeU32(sectorData, SEQUENCE_AT, sequence);
  // NEW, not VALID: a bootloader with rollback then returns to the old firmware if this cannot start
  writeU32(sectorData, STATE_AT, STATE_NEW);
  writeU32(sectorData, CRC_AT, sequenceCrc(sequence));
  return { slot: slotFor(sequence, 2), sequence, sector, sectorData };
}

// ---- the USB port

const ESPRESSIF = { usbVendorId: 0x303a };
const SEEED = { usbVendorId: 0x2886 };
const SILICON_LABS = { usbVendorId: 0x10c4 };   // USB-UART bridges
const WCH = { usbVendorId: 0x1a86 };            // more of them

/** Shows the browser's device picker. Must run inside a click, before anything is awaited. */
export function requestPort(device) {
  const filters = device.method === 'ota' ? [ESPRESSIF] : [ESPRESSIF, SEEED, SILICON_LABS, WCH];
  return navigator.serial.requestPort({ filters });
}

/** Holds a port open after a flash, reading and discarding, until the next flash releases it. */
class PortHolder {
  constructor(port) {
    this.port = port;
    this.reader = port.readable.getReader();
    this.finished = this.discard();
  }

  async discard() {
    try {
      let done = false;
      while (!done) ({ done } = await this.reader.read());
    } catch { /* unplugged */ }
    this.reader.releaseLock();
  }

  async release() {
    try {
      await this.reader.cancel();
      await this.finished;
      await this.port.close();
    } catch { /* unplugged */ }
  }
}

let heldPort = null;

// ---- flashing

/** The steps of each method, in the order that Flasher reports them. */
export const STEPS = {
  ota: ['Connect', 'Read the partition table', 'Write the firmware', 'Select the new firmware', 'Disconnect'],
  full: ['Connect', 'Write the bootloader, partition table and firmware', 'Restart the reader'],
  app: ['Connect', 'Read the partition table', 'Write the firmware', 'Restart the reader'],
};

/**
 * Flashes one reader, described by {name, chip, method, reopen}. The methods:
 *   ota   writes the spare app slot, then selects it in otadata. For the Xteink readers.
 *   full  writes the bootloader, partition table, otadata and slot 0, because these vendors' own
 *         boot files cannot start this firmware. Saved settings (NVS) are left alone.
 *   app   writes only the app partition that the vendor's bootloader starts. For the BOOX Picco.
 *
 * onStep(index) is called as each of STEPS[method] starts, and onProgress(0..1) during writes.
 */
export class Flasher {
  constructor(port, device, { onStep = () => {}, onProgress = () => {} } = {}) {
    this.port = port;
    this.device = device;
    this.onStep = onStep;
    this.onProgress = onProgress;
    this.loader = null;   // the esptool-js session, while connected
  }

  /** images: {firmware}, and for the `full` method also {bootloader, partitions, otadata}. */
  async run(images) {
    // everything that can be checked without the reader is checked before touching it
    await checkImage(images.firmware, this.device.chip);
    const fullWrites = this.device.method === 'full' ? this.planFullInstall(images) : null;
    try {
      if (this.device.method === 'ota') await this.installToSpareSlot(images.firmware);
      else if (this.device.method === 'full') await this.installEverything(fullWrites);
      else await this.installAppOnly(images.firmware);
    } catch (error) {
      await this.disconnect().catch(() => {});   // the port may be gone; report the first error
      throw error;
    }
  }

  async installToSpareSlot(firmware) {
    this.onStep(0);
    await this.connect();

    this.onStep(1);
    const table = await this.readTable();
    const slots = [findPartition(table, 'ota_0'), findPartition(table, 'ota_1')];
    const otadata = findPartition(table, 'otadata');
    const next = planSwitch(await this.read(otadata.offset, OTADATA_SIZE));
    const spareSlot = slots[next.slot];
    checkFits(firmware, spareSlot);

    this.onStep(2);
    await this.write([{ address: spareSlot.offset, data: firmware }]);

    this.onStep(3);
    await this.write([{ address: otadata.offset + next.sector * SECTOR_SIZE, data: next.sectorData }]);
    const selected = activeEntry(await this.read(otadata.offset, OTADATA_SIZE));
    if (selected?.sequence !== next.sequence) {
      throw new Error('The reader did not keep the new boot selection. Its old firmware should still start.');
    }

    // no reset over USB: these readers need a power cycle, which the page asks for
    this.onStep(4);
    await this.disconnect();
  }

  async installEverything(writes) {
    this.onStep(0);
    await this.connect();
    this.onStep(1);
    await this.write(writes);
    this.onStep(2);
    await this.restart();
  }

  async installAppOnly(firmware) {
    this.onStep(0);
    await this.connect();

    this.onStep(1);
    const table = await this.readTable();
    // only OTA slots: on the Picco the `factory` partition is the vendor's recovery image
    const slots = ['ota_0', 'ota_1']
      .filter((type) => table.some((p) => p.type === type))
      .map((type) => findPartition(table, type));
    if (!slots.length) throw new Error("The reader's partition table has no app partition.");
    const otadata = findPartition(table, 'otadata');
    const active = activeEntry(await this.read(otadata.offset, OTADATA_SIZE));
    const bootSlot = slots[active ? slotFor(active.sequence, slots.length) : 0];
    checkFits(firmware, bootSlot);

    this.onStep(2);
    await this.write([{ address: bootSlot.offset, data: firmware }]);
    this.onStep(3);
    await this.restart();
  }

  /** Checks this site's boot files for the reader and returns the writes of a full install. */
  planFullInstall({ firmware, bootloader, partitions, otadata }) {
    const bootloaderFits = bootloader.length <= TABLE_OFFSET - BOOTLOADER_OFFSET;
    const bootloaderChip = CHIP_NAMES[readU16(bootloader, IMAGE_CHIP_ID_AT)];
    if (bootloader[0] !== IMAGE_MAGIC || bootloaderChip !== this.device.chip || !bootloaderFits) {
      throw new Error('The bootloader on this site is not usable for this reader.');
    }
    const table = parseTable(partitions);
    const otadataPartition = findPartition(table, 'otadata');
    const firstSlot = findPartition(table, 'ota_0');
    if (partitions.length > SECTOR_SIZE || otadata.length > otadataPartition.size) {
      throw new Error('The boot files on this site are not usable for this reader.');
    }
    checkFits(firmware, firstSlot);
    return [
      { address: BOOTLOADER_OFFSET, data: bootloader },
      { address: TABLE_OFFSET, data: partitions },
      { address: otadataPartition.offset, data: otadata },
      { address: firstSlot.offset, data: firmware },
    ];
  }

  async connect() {
    await heldPort?.release();
    heldPort = null;

    const { ESPLoader, Transport } = await import('./vendor/esptool.js');
    this.loader = new ESPLoader({
      transport: new Transport(this.port, false),
      romBaudrate: 115200,
      baudrate: this.device.method === 'full' ? 921600 : 115200,   // as CrossPoint's flasher does
      enableTracing: false,
      // the default 255-byte buffer drops most of a flash read packet on macOS
      serialOptions: { bufferSize: 65536 },
    });
    await this.loader.main();

    const chip = this.loader.chip?.CHIP_NAME;
    if (chip !== this.device.chip) {
      throw new Error(`The connected device has an ${chip || 'unknown chip'}, but the ${this.device.name} has an ${this.device.chip}. Nothing was written.`);
    }
    if (chip === 'ESP32-S3') await this.disableWatchdogs();
  }

  /**
   * A watchdog that the old firmware left running can reset an ESP32-S3 in the middle of a flash
   * over its built-in USB. esptool.py turns them off (ESP32S3ROM.disable_watchdogs); esptool-js
   * does not. Each one's settings are locked until a key is written to its write-protect register.
   */
  async disableWatchdogs() {
    const USB_KIND = 0x3fcef14c, BUILT_IN_USB = 4;
    const RTC_CONFIG = 0x60008098, RTC_PROTECT = 0x600080b0, RTC_KEY = 0x50d83aa1;
    const SUPER_CONFIG = 0x600080b4, SUPER_PROTECT = 0x600080b8, SUPER_KEY = 0x8f1d312a;
    const SUPER_AUTO_FEED = 0x80000000;
    const LOCK = 0;

    const { loader } = this;
    if (((await loader.readReg(USB_KIND)) & 0xff) !== BUILT_IN_USB) return;

    await loader.writeReg(RTC_PROTECT, RTC_KEY);
    await loader.writeReg(RTC_CONFIG, 0);
    await loader.writeReg(RTC_PROTECT, LOCK);

    await loader.writeReg(SUPER_PROTECT, SUPER_KEY);
    const config = await loader.readReg(SUPER_CONFIG);
    await loader.writeReg(SUPER_CONFIG, (config | SUPER_AUTO_FEED) >>> 0);
    await loader.writeReg(SUPER_PROTECT, LOCK);
  }

  async readTable() {
    return parseTable(await this.read(TABLE_OFFSET, SECTOR_SIZE));
  }

  /**
   * Reads flash. Replaces esptool-js's readFlash(), whose 4 KB packets can silently lose bytes over
   * built-in USB and stall; 256-byte packets, each acknowledged before the next, do not.
   */
  async read(address, size) {
    const PACKET_SIZE = 256, PACKETS_IN_FLIGHT = 1, TIMEOUT_MS = 3000;
    const { loader } = this;
    const { transport } = loader;

    await loader.checkCommand('read flash', loader.ESP_READ_FLASH, packU32(address, size, PACKET_SIZE, PACKETS_IN_FLIGHT));
    const data = new Uint8Array(size);
    let received = 0;
    while (received < size) {
      const packet = await transport.read(TIMEOUT_MS);
      if (packet.length > size - received) throw new Error('The reader sent more flash data than was asked for.');
      data.set(packet, received);
      received += packet.length;
      if (packet.length) await transport.write(packU32(received));   // the acknowledgement
    }

    const expectedMd5 = toHex(await transport.read(TIMEOUT_MS));
    if (md5(data) !== expectedMd5) throw new Error('Flash data from the reader arrived damaged. Try again.');
    return data;
  }

  /** Writes [{address, data}]. After each one, esptool-js compares the flash's MD5 with the data's. */
  async write(writes) {
    const totalBytes = writes.reduce((sum, { data }) => sum + data.length, 0);
    const bytesBefore = (index) => writes.slice(0, index).reduce((sum, { data }) => sum + data.length, 0);
    await this.loader.writeFlash({
      fileArray: writes,
      flashSize: 'keep',
      flashMode: 'keep',
      flashFreq: 'keep',
      eraseAll: false,
      compress: true,
      calculateMD5Hash: md5,
      // sent and toSend count compressed bytes, so scale them to the write's real size
      reportProgress: (index, sent, toSend) => {
        const written = writes[index].data.length * (sent / toSend);
        this.onProgress((bytesBefore(index) + written) / totalBytes);
      },
    });
  }

  /** Releases the port. Without `reset`, the chip stays in flashing mode until a power cycle. */
  async disconnect({ reset = false } = {}) {
    const { loader } = this;
    if (!loader) return;
    this.loader = null;
    const { transport } = loader;
    // DTR selects download mode and RTS holds the chip in reset
    try {
      await transport.setDTR(false);
      if (reset) {
        await transport.setRTS(true);
        await sleep(100);
      }
      await loader.after(reset ? 'hard_reset' : 'no_reset_stub');
      // release both before closing, or closing can itself reset the chip into download mode
      await transport.setDTR(false);
      await transport.setRTS(false);
      await sleep(100);
    } finally {
      await transport.disconnect();
    }
  }

  /** The flash is written and verified by now, so a failed restart is not a failed install. */
  async restart() {
    try {
      await this.disconnect({ reset: true });
      if (this.device.reopen) await this.resetThroughNewConnection();
    } catch (error) {
      console.warn('The restart over USB failed', error);
    }
  }

  /** Some readers only restart on a second reset, through a reopened port that then stays open. */
  async resetThroughNewConnection() {
    await sleep(3000);   // the reader's USB takes a moment to come back
    await this.reopenPort(10000);
    heldPort = new PortHolder(this.port);
    const setReset = (held) => this.port.setSignals({ dataTerminalReady: false, requestToSend: held });
    await setReset(false);
    await sleep(50);
    await setReset(true);
    await sleep(100);
    await setReset(false);
  }

  async reopenPort(timeoutMs) {
    const deadline = Date.now() + timeoutMs;
    for (;;) {
      try {
        await this.port.open({ baudRate: 115200 });
        return;
      } catch (error) {
        if (Date.now() >= deadline) throw error;
        await sleep(250);
      }
    }
  }
}
