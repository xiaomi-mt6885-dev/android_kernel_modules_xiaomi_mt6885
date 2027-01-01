# Investigating a Cezanne wake stall

Capture the running kernel before restarting the composer. With a privileged
shell on a J10 diagnostic build, run the following from the modules root.

```sh
adb shell su -c sh < cezanne/display/snapshot.sh > j10-wake.txt
```

The script samples the DSI and Mali nodes three times, one second apart.
It then requests Android's display state with a two-second timeout. Both
nodes have mode 0400. Reads use trylocks and may report busy or partial
results. The nodes do not start tracing, signal fences or wake the panel.

## Reading a sample

* `crtc_present` is the latest allocated primary present index.
  `cur_present` is the driver's commit or retrigger index. `state_present`
  is the property on the installed CRTC state. Check `active`, `fps`,
  `doze` and `doze_changed` before comparing indices across a modeset.
* `gce_present` samples the command queue slot. Compare it with
  `crtc_rel_present` and the value of the layer identified by `present_id`.
  When the CRTC is off, both counters can legitimately reset to zero.
* Match Mali fence `id` to layer `context` and sequence number within that
  boot. An array can report its first pending member. Look for the same
  unfinished dependency across samples. A still lock screen with equal
  counters and zero atoms is normal. A short backlog during animation
  can also be normal. The nodes are sampled in sequence, without a shared
  lock across drivers.

On 076 the allocated index stayed at 6039 with the GCE slot and primary
timeline at 6036. SurfaceFlinger jobs were waiting on 6037 and 6038.
On 083 SurfaceFlinger blocked in Fence::waitForever during queueBuffer.
The matching driver snapshots were missing for that incident.

On 085 the first short transition sampled allocated 754, current and
installed 753, and GCE and released 752. All converged to 827 after wake.
Two later transitions sampled active=0 and zero backlight. All five wake
checks settled at 120 Hz with equal indices, zero Mali atoms, the original
SurfaceFlinger PID and Android reporting a ready screen. These measurements
validate the diagnostic path. The intermittent stall remains open.
