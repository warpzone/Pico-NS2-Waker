# Third Party Notices

## RenHDrum

The DualSense haptics DSP and Bluetooth PCM conversion in this firmware are a
source-structured port of the RenHDrum implementation by Three-Dola. RenHDrum
does not decode raw rumble reports received from a Switch; the Switch report
parsers in this firmware are device-specific adapters. This project uses the
MIT license option offered by RenHDrum. The port is adapted for Pico 2 W timing
and its existing DualSense Bluetooth report transport.

Unmodified reference copies of the relevant upstream Rust files are stored in
`third_party/renhdrum/` to make future source comparisons and updates direct.

RenHDrum: <https://github.com/trzz1214/RenHDrum>
Reference snapshot: `main` at commit
[`546460844ae0c29d702849a2982ef76ad7a3afb0`](https://github.com/trzz1214/RenHDrum/commit/546460844ae0c29d702849a2982ef76ad7a3afb0),
dated 2026-12-26.

```text
MIT License

Copyright (c) 2026 Three-Dola

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```
