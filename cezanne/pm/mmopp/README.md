# J10 MMDVFS and DVFSRC constraints

Build from the modules checkout with a matching 6.18.39 GKI checkout.
The host tests use the stock sources, libfdt.so.1 and the saved LK tag in
`../backups/live.dtb`. The candidate DTB itself stays unchanged.

```sh
export MMOPP_OUT=../out/j10-069/all105/pm/mmopp
bash cezanne/pm/mmopp/build.sh
CC=gcc bash cezanne/pm/mmopp/test.sh ../out/j10-069/all105/combined/merged.dtb
CC=clang bash cezanne/pm/mmopp/test.sh ../out/j10-069/all105/combined/merged.dtb
```

Load `j10-mmopp.ko` on demand before the first dependent driver. It has
no OF alias and leaves both hardware nodes available to a future controller.
It checks the board, DVFSRC resources, J10 VCORE phandle, TOPCKGEN clock
IDs, VOPP order and mux table. LK must supply the actual little-endian
devinfo tag. The nominal MT6885 user-build voltages use word 134 bits 2:0
with the stock maximum adjustment of 50 mV. No aging or test-mode profile
is supported. The original J10 maps VCORE to MT6359P **buck_vgpu11**.
This matches `dvfsrc_vcore_requlator` in the 4.14 MT6885 driver.

## Kernel consumers

The module registers ten clockless platform devices named
`j10-mmopp-{disp,mdp,cam,img,img2,venc,vdec,dpe,ipe,ccu}`. Each has four
available Linux OPP entries in Hz, nominal microvolts and performance
levels 1 through 4 in ascending order. These logical endpoints have their
own PM QoS constraints. Registering OPPs on the real hardware devices
would risk colliding with existing providers or discovering a live clock.

Include `j10-mmopp.h` and supply the generated `build/Module.symvers`
through `KBUILD_EXTRA_SYMBOLS`. Keep the module dependency for the lifetime
of any request. Consumers can obtain a borrowed endpoint with
`j10_mmopp_device(domain)`, query the OPP core and use standard
`dev_pm_qos_add_request`, `dev_pm_qos_update_request` and
`dev_pm_qos_remove_request`. Use DEV_PM_QOS_MIN_FREQUENCY for a floor
and DEV_PM_QOS_MAX_FREQUENCY for a cap, both **in kHz**. A zero floor
withdraws that client's frequency demand. Release requests before unload.
Stock IMG2, IPE and CCU followed the global step without their own QoS
classes. All ten endpoints participate in the shared bounds here.

Call `j10_mmopp_resolve(ddr, &plan)` in sleepable context after changing
requests. Supply a stock DDR OPP index from 0 to 6, fastest first, or
`J10_DDR_UNREQ`. The resolver chooses the slowest shared step satisfying
all ten domains. It intersects the MM voltage floor with the supplied DDR
floor using the 22 legal MT6885 pairs. A faster DDR requirement can raise
the predicted VCORE without changing the mux step. The returned mux and
source IDs are TOPCKGEN IDs, while the raw DT step rows contain indices
into the clock list. Stock MM rates are integer MHz. They represent nominal
settings only. DDR indices are retained because DRAMC calibration and
runtime rate tables are unavailable.

On success inspect `mm_requested` and `ddr_requested`. With no request,
the lowest step is a lookup baseline and the corresponding vote should
remain released. The resolver rejects overrange requests and conflicting
caps with -ERANGE. It verifies that all ten selected OPPs are still
available at the expected level and voltage, then checks for changed QoS
values. Retry -EAGAIN after the competing update. Two equal samples do
not provide atomicity. A future hardware owner still needs serialization,
a fresh check before each transition and rollback on failure.

The module has no clock, regulator, MMIO, SMC, bandwidth vote or devfreq
transition path. No active 105 driver consumes these endpoints yet.
The stock high-frequency sequence raises VCORE before switching muxes.
On the way down, muxes change before lowering or releasing VCORE.
Firmware ownership, DRAMC state, other system votes and physical voltage
verification remain prerequisites for real transitions.

## Validation

The build checks KMI imports and the prebuilt CRCs, both local exports,
absence of hardware control calls and lack of auto-loading aliases.
At initialization the module exercises temporary camera and display QoS
requests on its own endpoints and unwinds all registrations on failure.
The host tests compile the same initialization, resolution and teardown
code with simulated OPP and QoS calls and real DT properties. They compare
with stock `drivers/devfreq/helio-dvfsrc-v3/helio-dvfsrc-opp-mt6885.c`
and `drivers/misc/mediatek/mmdvfs/mmdvfs_pmqos.c`. A host pass cannot
establish device loading, firmware acceptance, power savings or stability.
