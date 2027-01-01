#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Apply the J10 worker to a disposable CONNAC 2.0 staging tree."""
import argparse
from pathlib import Path
from shutil import copyfile


def once(source, old, new):
    if source.count(old) != 1:
        raise ValueError(f"Expected exactly one match for {old!r}")
    return source.replace(old, new)


def replace_body(src, signature, body):
    begin = signature + "\n{\n"
    a = src.index(begin) + len(begin)
    b = src.index("\n}", a)
    return once(src, begin + src[a:b], begin + body)


def adapt_wmt(src):
    src = once(src, '#include "wifi_pwr_on.h"',
               '#include "wifi_pwr_on.h"\n#include "j10_worker.h"')
    src = replace_body(src, 'int32_t get_wifi_powered_status(void)',
                       '\treturn j10_wlan_active_or_busy();')
    src = replace_body(src, 'int32_t get_wifi_process_status(void)',
                       '\treturn READ_ONCE(write_processing) || j10_wlan_busy();')
    src = once(src, 'pre_cal_ongoing = fgIsPreCal;',
               'WRITE_ONCE(pre_cal_ongoing, fgIsPreCal);')
    src = replace_body(src, 'uint8_t get_pre_cal_status(void)',
                       '\treturn READ_ONCE(pre_cal_ongoing);')

    # wr_mtx serializes commands, but a timed-out callback can outlive a write.
    # Refresh the legacy mode cache before either fast path can use it.
    branch = "\t\tif (local[0] == '0') {"
    src = once(src, branch, """#if (CFG_ANDORID_CONNINFRA_SUPPORT == 1)
		if (local[0] == '0' || local[0] == '1' ||
		    local[0] == 'S' || local[0] == 'P' || local[0] == 'A') {
			if (j10_wlan_busy()) {
				retval = -EBUSY;
				goto done;
			}
			powered = j10_wlan_is_active();
			if (!powered)
				wlan_mode = WLAN_MODE_HALT;
		}
#endif
""" + branch)
    src = once(src, '\tdown(&wr_mtx);\n\n\tif (powered == 1) {',
               '''	down(&wr_mtx);
#if (CFG_ANDORID_CONNINFRA_SUPPORT == 1)
	powered = j10_wlan_is_active();
#endif

	if (powered == 1) {''')
    start = src.index('\t\t\t/*\n\t\t\t * mtk_wland_thread_main will check')
    stop = src.index('\n#else', start)
    if 'g_fgIsWiFiOn = MTK_WCN_BOOL_FALSE;' not in src[start:stop]:
        raise ValueError("Unknown reset path")
    return once(src, src[start:stop],
                '\t\t\tif (j10_wlan_reset_on() == MTK_WCN_BOOL_FALSE) {')


def adapt_axi(src):
    begin = src.index("static void mtk_axi_remove(")
    end = src.index("\n}", begin)
    fn = src[begin:end]
    unmap = fn.index("\taxiCsrIounmap(pdev);")
    start = fn.index("#if CFG_MTK_ANDROID_WMT")
    stop = fn.index("\tplatform_set_drvdata(pdev, NULL);")
    if not (unmap < fn.index("axiFreeHifMem(pdev);") < start <
            fn.index("mtk_wcn_wlan_unreg();") < stop):
        raise ValueError("Unknown AXI teardown order")
    return once(src, fn, fn[:unmap] + fn[start:stop] + "\n" +
                fn[unmap:start] + fn[stop:])


def stage(root):
    here = Path(__file__).resolve().parent
    adapter = root / "wifi-adaptor"
    if adapter.resolve() == here.parents[2] / "cannon/wifi-adaptor":
        raise ValueError("Use a staging tree, not the shared Cannon sources")
    wmt = adapter / "wmt_cdev_wifi.c"
    axi = root / "gen4m/os/linux/hif/axi/axi.c"
    header = adapter / "wifi_pwr_on.h"
    changes = {
        wmt: adapt_wmt(wmt.read_text()),
        axi: adapt_axi(axi.read_text()),
        header: once(header.read_text(),
                     "extern wlan_probe_cb mtk_wlan_probe_function;\n"
                     "extern wlan_remove_cb mtk_wlan_remove_function;\n\n"
                     "extern bool g_fgIsWiFiOn;\n", ""),
    }
    for path, body in changes.items():
        path.write_text(body)
    for name in ("wifi_pwr_on.c", "j10_worker.h"):
        copyfile(here / name, adapter / name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    stage(parser.parse_args().root.resolve())
