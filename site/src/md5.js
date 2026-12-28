// MD5 (RFC 1321). The flasher chip reports checksums of its flash as MD5, and the browser's own
// crypto API does not offer it. The constants and the mixing steps are the RFC's; its test vectors
// are in site/test/flasher.test.mjs. Used to catch transfer errors, not for security.

const BLOCK_SIZE = 64;
const SINES = Int32Array.from({ length: 64 }, (_, i) => Math.floor(Math.abs(Math.sin(i + 1)) * 2 ** 32));

// The 64 steps of a block come in four rounds of 16. Each round has its own mixing function,
// order of reading the block's 16 words, and cycle of four rotations.
const ROUNDS = [
  { mix: (b, c, d) => (b & c) | (~b & d), word: (i) => i, rotations: [7, 12, 17, 22] },
  { mix: (b, c, d) => (d & b) | (~d & c), word: (i) => (5 * i + 1) % 16, rotations: [5, 9, 14, 20] },
  { mix: (b, c, d) => b ^ c ^ d, word: (i) => (3 * i + 5) % 16, rotations: [4, 11, 16, 23] },
  { mix: (b, c, d) => c ^ (b | ~d), word: (i) => (7 * i) % 16, rotations: [6, 10, 15, 21] },
];

const rotateLeft = (value, bits) => (value << bits) | (value >>> (32 - bits));

/** The message, a 0x80 byte, zeros up to a whole block, and the message's length in bits. */
function pad(message) {
  const lengthFieldSize = 8;
  const blocks = Math.floor((message.length + lengthFieldSize) / BLOCK_SIZE) + 1;
  const padded = new Uint8Array(blocks * BLOCK_SIZE);
  padded.set(message);
  padded[message.length] = 0x80;
  new DataView(padded.buffer).setBigUint64(padded.length - lengthFieldSize, BigInt(message.length) * 8n, true);
  return padded;
}

/** The MD5 of a Uint8Array, as lower-case hex. */
export function md5(message) {
  const padded = pad(message);
  const view = new DataView(padded.buffer);
  const state = Int32Array.of(0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476);

  for (let block = 0; block < padded.length; block += BLOCK_SIZE) {
    let [a, b, c, d] = state;
    for (let i = 0; i < 64; i++) {
      const round = ROUNDS[i >> 4];
      const word = view.getInt32(block + 4 * round.word(i), true);
      const sum = (a + round.mix(b, c, d) + SINES[i] + word) | 0;
      a = d;
      d = c;
      c = b;
      b = (b + rotateLeft(sum, round.rotations[i % 4])) | 0;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
  }

  const digest = new DataView(new ArrayBuffer(16));
  state.forEach((value, i) => digest.setInt32(4 * i, value, true));
  return toHex(new Uint8Array(digest.buffer));
}

export function toHex(bytes) {
  return Array.from(bytes, (byte) => byte.toString(16).padStart(2, '0')).join('');
}
