# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the actual clock implementation with a mock regmap and validate the J10 merge."""
from pathlib import Path
import shutil
import subprocess as sp

import dt

here = Path(__file__).resolve().parent
out = here.parents[2] / "out"
work = out / "spi067"
work.mkdir(exist_ok=True)
header = (here / "j10-spi-clock.h").read_text()
driver = header[header.index("#define J10_SPI_CFG"):header.index("static const struct clk_ops")]
mock = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <stddef.h>
typedef uint32_t u32;
typedef uint64_t u64;
#define BIT(n) (1u << (n))
#define GENMASK(h,l) (((1u << ((h)+1))-1) & ~((1u<<(l))-1))
#define DIV_ROUND_UP_ULL(a,b) (((a)+(b)-1)/(b))
#define container_of(p,t,m) ((t*)((char*)(p)-offsetof(t,m)))
#define pr_warn_ratelimited(...) assert(0)
struct clk_hw { int unused; };
struct regmap { u32 r[256]; };
static struct regmap top, infra, apmixed;
static int writes, timeout, fail_read;
static int regmap_read(struct regmap *m, u32 r, u32 *v) {
    if (fail_read) return -EIO;
    *v = m->r[r/4]; return 0;
}
static int regmap_write(struct regmap *m, u32 r, u32 v) {
    assert(m==&infra && (r==0xa4 || r==0xa8) && v==BIT(6));
    ++writes;
    if (r==0xa4) m->r[0xac/4] |= v;
    else if (!timeout) m->r[0xac/4] &= ~v;
    return 0;
}
#define regmap_read_poll_timeout(m,r,v,c,x,y) (regmap_read(m,r,&v), (c)?0:-ETIMEDOUT)
"""
tests = r"""
int main(void) {
    struct j10_spi_gate g = { .top=&top, .infra=&infra, .apmixed=&apmixed };
    assert(j10_spi_rate(&g.hw,0) == 26000000);
    top.r[0x70/4] = BIT(31);
    assert(!j10_spi_rate(&g.hw,0));
    top.r[0x70/4] = 1u<<24;
    assert(!j10_spi_rate(&g.hw,0));
    apmixed.r[0x340/4] = 1;
    apmixed.r[0x344/4] = 105u << 14;
    assert(j10_spi_rate(&g.hw,0) == 136500000);
    top.r[0x70/4] = 2u<<24;
    assert(j10_spi_rate(&g.hw,0) == 113750000);
    top.r[0x70/4] = 3u<<24;
    apmixed.r[0x350/4] = 1;
    apmixed.r[0x354/4] = (100u<<14) | BIT(24);
    g.rate = j10_spi_rate(&g.hw,0);
    assert(g.rate == 325000000);
    assert(!j10_spi_prepare(&g.hw));
    j10_spi_unprepare(&g.hw);
    assert(writes == 0);
    infra.r[0xac/4] = BIT(6)|BIT(9);
    assert(!j10_spi_prepare(&g.hw));
    assert(infra.r[0xac/4] == BIT(9));
    j10_spi_unprepare(&g.hw);
    assert(writes == 2 && infra.r[0xac/4] == (BIT(6)|BIT(9)));
    timeout = 1;
    assert(j10_spi_prepare(&g.hw) == -ETIMEDOUT);
    assert(writes == 4 && infra.r[0xac/4] == (BIT(6)|BIT(9)));
    fail_read = 1;
    assert(j10_spi_prepare(&g.hw) == -EIO && writes == 4);
    fail_read = 0;
    top.r[0x70/4] = 0;
    assert(j10_spi_prepare(&g.hw) == -EIO && writes == 4);
    puts("J10 SPI sources, postdiv, gated mux, preservation, rollback, read and rate failures PASS");
}
"""
src = work / "clock-test.c"
src.write_text(mock + driver + tests)
sp.run(["cc", "-Wall", "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all",
        src, "-o", work / "clock-test"], check=True)
sp.run([work / "clock-test"], check=True)
sp.run(["python3", "-B", here / "dt.py", out / "cezanne.dtb", out / "overlay.dtbo", work], check=True)
merged = work / "spi1-merged.dtb"
bad = work / "bad.dtb"
for node, key, data in [(dt.SOCKET, "vfp-supply", "ef"), (dt.SPI, "mediatek,pad-select", "1"),
                        ("/fingerprint", "interrupts", "e 1 e 0")]:
    shutil.copyfile(merged, bad)
    sp.run(["fdtput", "-t", "x", bad, node, key, *data.split()], check=True)
    try:
        dt.verify(bad)
    except ValueError:
        continue
    raise AssertionError(f"{key} accepted a wrong resource")
bad.unlink()
print("Wrong supply, pad selection and interrupt rejected PASS")
