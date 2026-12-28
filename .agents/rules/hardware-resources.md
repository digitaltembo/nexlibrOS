## Platform and Hardware Constraints

### Hardware Specs

**X4 Pro (default target, `x4pro`)**

* MCU: ESP32-S3, dual-core Xtensa LX7
* Memory: 8MB PSRAM, 16MB flash. Internal RAM is still scarce: task stacks, DMA
  buffers, and data used while the flash cache is disabled must live there.
* Display: 800x480 E-Ink, one 48,000-byte framebuffer (800 × 480 ÷ 8). The panel
  controller varies by production batch and is detected at boot.
* Input: GT911 touch with a capacitive Home key, left and right page buttons, and
  a power button. There is no physical Back or Confirm button.
* Other: warm/cold frontlight, RTC, SDMMC card slot, USB drive mode

Details: [X4 Pro support](../../freeink-sdk/docs/xteink-x4pro-support.md).

**Other boards (best effort)**

* `default` is the X3/X4: single-core RISC-V ESP32-C3, ~380KB usable RAM, no
  PSRAM, buttons only. It is the tightest target. The X3 panel is 792x528, with a
  52,272-byte framebuffer.
* `platformio.ini` also defines `sticky`, `x4c` (buttons only), `papermono`,
  `metalio_eink4`, `eego_a4`, and `picco`. The release workflow builds them all.
  An SDK profile or a passing build is not evidence of device verification.

X4 Pro features may use PSRAM and touch freely. Gate them with `BOARD_HAS_PSRAM`,
`BoardConfig::hasTouch()`, or the matching capability so other boards still build
and run. They may omit the feature; do not shrink the X4 Pro version to fit the C3.

Budget internal RAM and PSRAM separately with `HalMemory::getInternalHeap()`
and `getPsramHeap()`, including `largestBlockBytes`; a combined free-heap
reading can hide internal-heap pressure. `HalMemory::allocatePsram()` returns
null rather than falling back to internal RAM. Preserve that failure contract.

### The Resource Protocol

1. Stack Safety: Limit local function variables to < 256 bytes. Task stacks are small on every board; use std::unique_ptr or static pools for larger buffers.
2. Heap Fragmentation: Avoid repeated new/delete in loops. Allocate buffers once during onEnter() and reuse them.
3. Flash Persistence: Give large immutable tables static storage and const qualification so the linker can place them in flash. Check the build map for material memory claims; data needed while the flash cache is disabled must be in accessible internal RAM.
4. String Policy: std::string and Arduino String are acceptable in cold file-I/O/setup paths. Hot/render paths use std::string_view for read-only access and snprintf with fixed char[] buffers; an unavoidable std::string must reserve storage first.
5. User-facing strings follow the [translation workflow](generated-files-cache.md#translation-workflow).
6. `constexpr` First: Use `constexpr` for compile-time constants and lookup tables, and `static constexpr` for class-level constants. This enables constant evaluation; it does not guarantee flash placement or remove runtime storage in every use.
7. `std::vector` Pre-allocation: Always call `.reserve(N)` before any `push_back()` loop. Each growth event allocates a new block (2×), copies all elements, then frees the old one — three heap operations that fragment DRAM. When the final size is unknown, estimate conservatively.
8. SD Persistence Throttling: Settings, state, credentials, and other `PersistableStore` JSON files live on SD under `/.crosspoint/` through `HalStorage`; SPIFFS is not mounted. Guard redundant writes and debounce progress saves to avoid serialization, SD I/O, and `storageMutex` cost.
9. Fallible storage follows the [checked-allocation contract](coding-standards.md#heap-buffer-allocation); budget peak coexistence during container growth, not just final size.

---
