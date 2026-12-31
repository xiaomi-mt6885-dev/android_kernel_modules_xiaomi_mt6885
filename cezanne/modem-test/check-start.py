# SPDX-License-Identifier: GPL-2.0-only
"""Check J10 modem startup order, SMEM, ring lengths and clock error paths."""

from common import ECCCI, extract, function, options, run_test, source


def main():
    args = options(__doc__)
    hif = source(ECCCI / "hif/ccci_hif.c")
    ccif = source(ECCCI / "hif/ccci_hif_ccif.c")
    dpmaif = source(ECCCI / "hif/ccci_dpmaif_com.c")
    modem = source(ECCCI / "fsm/modem_sys1.c")
    smem = source(ECCCI / "fsm/ap_md_mem.c")
    ring = source(ECCCI / "hif/ccci_ringbuf.h")
    flags = source(ECCCI / "fsm/ap_md_mem.h")
    queues = source(ECCCI / "hif/ccci_hif_ccif.h")
    code = extract(flags, "enum {", "};") + "};\n"
    code += extract(queues, "#define QUEUE_NUM ", "\n")
    code += extract(ring, "struct ccci_ringbuf {", "int ccci_ringbuf_readable")
    code += extract(ccif, "static int rx_queue_buffer_size_up_95", "/* for md gen98 chip */")
    code += function(ccif, "static int j10_check_ccif_rings(")
    code += function(smem, "static int j10_validate_smem(")
    code += function(ccif, "static int ccif_set_clk_on(")
    code += function(dpmaif, "static int dpmaif_set_clk(")
    for signature in ("int ccci_hif_late_init(", "int ccci_hif_stop(",
                      "int ccci_hif_start(", "void ccci_hif_enable_irq(",
                      "int ccci_hif_state_notification("):
        code += function(hif, signature)
    code += function(modem, "static int md_cd_start(")
    code += function(modem, "static int md_cd_stop(")
    run_test("start", code, args)


if __name__ == "__main__":
    main()
