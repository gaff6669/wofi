"""Host regression for the XiaoZhi MCP preview decoder (requires libpng16)."""
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

def fixture(w, h, interlace):
    passes = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4),
              (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)] if interlace else [(0, 0, 1, 1)]
    raw = bytearray()
    for x0, y0, dx, dy in passes:
        if x0 >= w:
            continue
        for y in range(y0, h, dy):
            raw.append(0)
            for x in range(x0, w, dx):
                raw.extend([x & 255, y & 255, 128, 255 if (x+y) % 3 else 0])
    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, interlace)) +
            chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))

root = Path(__file__).resolve().parents[1]
src = next((root / "BadgeFirmware").glob("*/esp32/components/muse/muse_xz_session.c")).read_text()
decoder = src[src.index("/* Downsample the reply"):src.index("static void mcp_tool_result_text")]
mock = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <png.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define heap_caps_malloc(n,c) ((void)(c), malloc(n))
#define heap_caps_calloc(n,m,c) ((void)(c), calloc(n,m))
#define heap_caps_free free
'''
main = r'''
int main(int argc, char **argv) {
    int w = atoi(argv[1]), h = atoi(argv[2]), dw = atoi(argv[3]), dh = atoi(argv[4]);
    int ow = 0, oh = 0;
    static uint8_t bytes[2*1024*1024];
    size_t n = fread(bytes, 1, sizeof(bytes), stdin);
    uint16_t *img = img_decode_rgb565(bytes, n, &ow, &oh);
    assert(img && ow == dw && oh == dh);
    for (int j = 0; j < dh; j++) for (int i = 0; i < dw; i++) {
        int x = (2*i+1)*w/(2*dw), y = (2*j+1)*h/(2*dh);
        int expected = (x+y)%3 ? ((x&248)<<8) | ((y&252)<<3) | 16 : 65535;
        assert(img[j*dw+i] == expected);
    }
    free(img);
    assert(!img_decode_rgb565(bytes, n/2, &ow, &oh));
    assert(ow == 0 && oh == 0);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as folder:
    p = Path(folder)
    (p / "test.c").write_text(mock + decoder + main)
    subprocess.run(["cc", "-std=gnu11", "-Wall", "-Werror", str(p / "test.c"), "-lpng16",
                    "-o", str(p / "test")], check=True)
    for dims in [(19, 11, 19, 11), (1024, 1024, 466, 466), (512, 1024, 233, 466)]:
        for interlaced in [0, 1]:
            subprocess.run([str(p / "test"), *map(str, dims)],
                           input=fixture(*dims[:2], interlaced), check=True, timeout=10)
print("PASS preview PNG, Adam7, alpha, downscaling and truncated inputs")
