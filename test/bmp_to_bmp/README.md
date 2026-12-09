# BMP row correctness tests

Build with the existing host-test CMake configuration:

```sh
cmake --build build/test --target BitmapRowDefaultTest BitmapRowC3EnabledTest BitmapRowS3ModelTest
ctest --test-dir build/test --output-on-failure -R 'BitmapPackedRowTest|BitmapBgrRowTest'
```

`BitmapRowC3EnabledTest` runs the full row matrix with optimized scalar ImageOps.
`BitmapRowDefaultTest` runs representative rows with the default non-S3 paths.
`BitmapRowS3ModelTest` runs the same representative rows and checks which kernels
dispatch. Host models do not execute hardware SIMD instructions.

`BitmapPackedRowTest.cpp` compares `Bitmap::readNextRow()` against independent
per-pixel palette mapping and packing. It covers all input byte values and all
1/2-bit palette-to-level mappings, identity/reversed/noncanonical/partial palettes,
odd widths, zeroed tails, BMP padding, both row orders, rewinds, and output
guards. It also checks 4-bit quantization and dithering across chunk boundaries,
8-bit fallback, and that a short read leaves the output untouched. The S3 model
checks that native shortcuts bypass unpacking and that the real 2- and 4-bit
fallback paths call it.

`BitmapBgrRowTest` checks packed rows against generated RGB values and their
independently calculated luminance. It covers BGR24 and unchanged BGRA32 controls,
primaries/mixed colors, row order/padding, widths 1..2048, chunk/vector tails,
unaligned and exact-sized buffers, both dither threshold sets, short reads and
ignored alpha. S3 model counts require the BGR coefficients for 24-bit rows and no
SIMD conversion for 32-bit rows. The ImageOps host suite separately checks every
24-bit color in both channel orders, all byte alignments and exact span bounds.

These tests do not measure performance.
