# Vendored code for the website's flasher

- `esptool.js`: Espressif's [esptool-js](https://github.com/espressif/esptool-js) (Apache-2.0) bundled
  with its flasher stubs and [pako](https://github.com/nodeca/pako) (MIT and Zlib). Copied unchanged from
  `src/lib/esptool.bundle.js` in
  [crosspoint-tools](https://github.com/crosspoint-reader/crosspoint-tools) at commit `38774c7a`, which
  carries one local patch: `setRTS()` no longer re-asserts a DTR line that was explicitly released.
  SHA-256 `247d4e4eb335deaa4940b0369e647dc4684f3997fbfe71bdd845a99d6ba4522e`.
- `LICENSE-crosspoint-tools`: the MIT license of crosspoint-tools, from which `site/src/flasher.js` is
  adapted.

To update, copy the bundle again, change the commit and hash here, run
`node --test site/test/flasher.test.mjs`, and flash a real reader before releasing.
