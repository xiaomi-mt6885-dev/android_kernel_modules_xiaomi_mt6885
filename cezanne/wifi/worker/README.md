# Cezanne MT6885 WLAN power worker

Each ON or OFF request owns the completion until both the caller and
the worker are done with it. The caller still has a 10 second deadline.
A task waiting on pre-calibration stops at that deadline. If a hardware
callback already began, the worker records its eventual result and keeps
new commands out until it returns. A stuck hardware callback therefore
still blocks new power operations and teardown.

The WMT write path checks the worker before accepting an already-on or
already-off request. The reset path forces a new probe. AXI removal
unregisters the callbacks and waits for the worker before unmapping
registers and freeing HIF memory.

## Local checks

From the modules root, with the matching ACK out-vendor and clang-r596125
under GKI (default $HOME/cannon/gki-6.18.39), run

~~~sh
export WORKER_OUT="$PWD/../out/j10-wifi-worker"
bash cezanne/wifi/worker/build.sh
bash cezanne/wifi/worker/test-adapter.sh
~~~

The first script links a private mock module with a 250 ms timeout, no
radio dependencies and no exported symbols. It checks imports against
the build tree and the prebuilt symbol table. The second script builds
the WMT adaptor from a scratch copy of the shared Cannon sources, checks
the order of AXI teardown, and compares all 18 exports with the 086
MT6885 adaptor on ACK 6.18.39. Preserve both the types and the original
parameter names when modifying the public functions. This kernel includes
the names in the symbol versions generated from DWARF.

For the complete J10 build, run the following once after applying the
platform patches to a disposable tree containing wifi-adaptor and gen4m,
before compiling either module.

~~~sh
python3 -B cezanne/wifi/worker/stage.py "$WIFI_OUT"
~~~

## Test coverage

On an idle J10 with the matching kernel and the real connectivity modules
unloaded, loading j10-wifi-worker-test.ko runs the test and unregisters
the mock callbacks. Read status and checks under
/sys/module/j10_wifi_worker_test/parameters and unload the test module
afterwards. No mock is used in the staged WMT build.

On build 090 with SELinux enforcing, five load/unload cycles each passed
58 checks with status=0, probe=9 and remove=6. Cases include failed and
duplicate requests, a retry during a delayed probe, a failed OFF after
late success, calibration timeout, reset failure and unregister while
a probe is still running. The mock never communicates with the chip.
Radio power, firmware boot, scan and association require separate tests.
