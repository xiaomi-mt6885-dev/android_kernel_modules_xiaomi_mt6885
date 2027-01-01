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
validate the diagnostic path. Those five wakes did not reproduce the stall.

## Lock screen present stall on J10

On 090 the first incident stopped at 771 with presents 772 through 774
allocated. A second incident reproduced with the device's MT6885 HWC and
system_ext SurfaceFlinger under tracing. The last released present was
1339. On the primary overlay thread, each of 1340 through 1342 reached
`triggerOverlaySession` and failed in `drm_atomic_set_property` on
`ICON_ENABLE=1`. The atomic ioctl returned `-EINVAL` before it could set
`PRESENT_FENCE`. Mali jobs waited on 1340 and 1341 while SurfaceFlinger
blocked in `BufferQueueProducer::queueBuffer` under `RenderSurface::queueBuffer`.
The original incident had no property trace.

The J10 HWC includes icon and enrollment state in its normal frame updates.
Advertise both flags as booleans and retain them in the CRTC state. Keep
`SKIP_CONFIG` at zero. This covers frame submission only. Fingerprint
authentication, illumination and panel appearance need separate checks.

### Reproduction and checks

1. Boot to the initial PIN lock screen. Wait for the backlight to dim
   while the CRTC remains active. On this device the brightness fell to 52.
2. Tap the lock screen, open the PIN prompt and go back. Wait for dim again.
   On the J10 test screen the following sequence triggered the icon update.
   Run it from an Android shell while the keyguard is showing.

   ```sh
   input tap 524 789
   sleep 0.05
   input swipe 540 1700 528 791 240
   ```

3. Match the HWC primary present index to the same thread's atomic
   properties and ioctl result. Confirm at least one frame with
   `ICON_ENABLE=1`, a matching `PRESENT_FENCE`, a successful return and a
   `dma_fence_signaled` event on the primary timeline. Regular screen
   off/on cycles alone can miss this path.

On 091 ten dim/wake cycles included 65 icon frames. All 65 completed.
Eight full off/on cycles and six power-key transitions followed, including
a longer stay in MiuiDozeService. All 4,775 allocated primary fences in
the combined trace (696 through 5470) signaled. Both service PIDs remained
stable. Six more dim/wake cycles with tracing removed ended at present
5901 with equal indices, a ready screen, 120 Hz and zero Mali atoms.
