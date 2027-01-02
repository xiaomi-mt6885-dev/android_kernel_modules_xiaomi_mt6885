# Deferred camera diagnostics

Run `bash cezanne/camera-hal/build-idle.sh` with `IDLE_DT` set to the
merged J10 DT and `IDLE_OUT` set to the output directory when overriding
the defaults. This builds two private diagnostics and two static arm64
test clients. No boot-time sensor power cycle or HAL property change is
part of the build.

| Module | Private device | Client |
| --- | --- | --- |
| j10-sen-idle.ko | /dev/j10-seninf | j10-sen-idle-check |
| j10-camera-idle.ko | /dev/j10-kd-camera | j10-camera-idle-check |

Both clients require CAP_SYS_ADMIN and can trigger power transitions.
Use them separately when the camera pipeline is idle and its providers
are bound. The MAIN client issues SET_DRIVER to perform one identification
attempt per module lifetime and checks descriptor queries. A failed probe
is cached to prevent repeated power cycling. Inspect cleanup and rail state
before retrying. Avoid competing camera and SENINF owners.

Host tests cover SENINF power and ABI handling, the main sensor ID sequence
and metadata query paths. The private clients do not test image capture
or production HAL operation. See aux/README.md for secondary cameras.
