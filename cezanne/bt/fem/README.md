# MT6885 Bluetooth front-end command

Run from the modules root with XAGA pointing at xaga-6.12-kernel. The
default checkout is ~/xaga/xaga-6.12-kernel. The host test takes the
Bluetooth function and ConnFEM declarations from Xaga revision
c56c40f5da138514b29eb07aef915aeff27a8594 and tests the patched code
with ASan and UBSan. The four-line offset on the original source is
expected because the J10 port adds four lines earlier in the file.

~~~sh
bash cezanne/bt/fem/test.sh
~~~

For a separate J10 port build, apply the patch once after the MT6885
changes and before compiling bt/6885. BT_STAGE is a disposable source
tree containing bt/6885. Skip the patch command if your build script
already stages this change. Only the second test requires this tree.

~~~sh
patch --batch --fuzz=0 -d "$BT_STAGE" -p1 < cezanne/bt/fem/connfem.patch
bash cezanne/bt/fem/test.sh "$BT_STAGE"
~~~

No external front end or a zero BT VID and PID skips the optional
command. A missing pin map or flag object on a configured board returns
the provider error before transmission. The original caller logs the
failure and continues its power sequence. A successful read preserves
the WMT packet layout. The test also simulates a subsequent command
replacing the result as soon as the semaphore is released.

## Reference and validation limits

MT6853T_xiaomi_custom_kernel at bd75cef17de4 uses the older STP/WMT
driver. In drivers/misc/mediatek/connectivity/bt/mt66xx/stp_chrdev_bt.c
its BT_open calls mtk_wcn_wmt_func_on(WMTDRV_TYPE_BT). That tree has
neither connfem_api.h nor btmtk_mt66xx.c, so it cannot supply the XAGA
input for this test.

On J10, the BT_ANTENNA_CFG build option controls separate antenna and
swap commands. The ConnFEM call precedes that conditional. The integrated
module imports all three ConnFEM getters. Both GCC and Clang passed the
standalone and staged host tests with ASan and UBSan. Those tests simulate
the transport. Module insertion, radio power, firmware responses, discovery
and pairing remain unverified.
