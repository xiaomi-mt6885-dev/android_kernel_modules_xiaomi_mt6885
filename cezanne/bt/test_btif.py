# SPDX-License-Identifier: GPL-2.0-only
"""Self-contained host tests for the J10 BTIF log and DT checks."""
import subprocess as sp
import tempfile
import unittest
from pathlib import Path

from check_btif import LINKS, RELEASE, inspect
from check_dt import check

FIFO = "MTK-BTIF[I]_btif_vfifo_init:alloc vFIFO succeed in arch64"
LOG = f"""Linux version {RELEASE} (build)
Machine model: MT6889Z/CZA
cezanne: module i2c-clock rc=0
j10-btif: gate 29 registered, enabled=0
MTK-BTIF[E]hal_btif_clk_get_and_prepare(286):[CCF]clk_btif=x
MTK-BTIF[E]hal_btif_clk_get_and_prepare(292):[CCF]clk_btif_apdma=x
MTK-BTIF[I]_btif_set_default_setting:get btif irq(201),register base(0xffff1000)
MTK-BTIF[I]_btif_set_default_setting:get register phy base(0x1100c000)
MTK-BTIF-DMA[I]hal_dma_set_default_setting:tx_dma irq(202),register base(0xffff2000)
MTK-BTIF-DMA[I]hal_dma_set_default_setting:get phy base dma_dir(1)(0x11000d80)
{FIFO}
MTK-BTIF-DMA[I]hal_dma_set_default_setting:rx_dma irq(203),register base(0xffff3000)
MTK-BTIF-DMA[I]hal_dma_set_default_setting:get phy base dma_dir(0)(0x11000e00)
{FIFO}
MTK-BTIF[I]_btif_rx_btm_init:btif_rxd start to work!
MTK-BTIF[I]_btif_tx_ctx_init:succeed
"""
SNAP = "\n".join([f"{mod} 1234 0 - Live 0x0000000000000000" for mod in
                  ("i2c_clock", "j10_btif_clock", "btif_drv")] + list(LINKS))


class TestLog(unittest.TestCase):
    def test_registered(self):
        self.assertEqual(inspect(LOG, SNAP), (0, [], []))
        self.assertEqual(inspect(LOG.replace("enabled=0", "enabled=1"), SNAP)[0], 0)
        other = "module bt_drv_6885: .gnu.linkonce.this_module section size must match"
        self.assertEqual(inspect(LOG + other, SNAP)[0], 0)

    def test_incomplete(self):
        for log, snap in ((LOG, ""), (LOG, SNAP.replace(LINKS[0], "")),
                          (LOG, SNAP.replace(LINKS[1], "")), (LOG, SNAP.replace("Live", "Loading")),
                          (LOG.replace("11000d80", "11000e00"), SNAP), (LOG.replace(FIFO, "", 1), SNAP),
                          (LOG.replace("start to work!", "unknown"), SNAP)):
            self.assertEqual(inspect(log, snap)[0], 2)

    def test_invalid(self):
        for log in (LOG + LOG, LOG.replace(RELEASE, "4.14"), LOG.replace("(202)", "(201)"),
                    LOG.replace("(203)", "(0)"), LOG.replace("0xffff1000", "0x0"),
                    LOG.replace(FIFO, "", 1) + FIFO, LOG + "MTK-BTIF[E]BTIF_init(1):BTIF Tx context init failed",
                    LOG + "mtk_btif: failed to prepare BTIF clocks"):
            self.assertEqual(inspect(log, SNAP)[0], 1)


DTS = """/dts-v1/;
/ {
    compatible = "xiaomi,cezanne";
    #address-cells = <2>;
    #size-cells = <2>;
    infra: infracfg_ao@10001000 {
        compatible = "mediatek,infracfg_ao", "syscon";
        reg = <0 0x10001000 0 0x1000>;
        #clock-cells = <1>;
    };
    btif@1100c000 {
        compatible = "mediatek,btif";
        reg = <0 0x1100c000 0 0x1000 0 0x11000d80 0 0x80 0 0x11000e00 0 0x80>;
        interrupts = <0 158 4 0 152 4 0 153 4>;
        clocks = <&infra 29 &infra 112>;
        clock-names = "btifc", "apdmac";
        status = "okay";
    };
};
"""


class TestDeviceTree(unittest.TestCase):
    def check_tree(self, text):
        with tempfile.TemporaryDirectory() as tmp:
            dtb = Path(tmp) / "btif.dtb"
            sp.run(["dtc", "-q", "-I", "dts", "-O", "dtb", "-o", dtb],
                   input=text, text=True, check=True)
            check(dtb, btif_only=True)

    def test_standalone(self):
        self.check_tree(DTS)

    def test_reject(self):
        for old, new in (("okay", "disabled"), ("&infra 29", "&infra 28"),
                         ("112", "113"), ("153", "152"), ("0x11000e00", "0x11000d80"),
                         ("apdmac", "dma"), ("#clock-cells = <1>", "#clock-cells = <0>")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                self.check_tree(DTS.replace(old, new))


if __name__ == "__main__":
    unittest.main()
