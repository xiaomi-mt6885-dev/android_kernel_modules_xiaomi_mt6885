# J10 multimedia modules

Run each build.sh from its directory. Set GKI to the ACK tree if needed.
JPEG, gates and VPU default to out/j10-069/all105/camera. VCU control
defaults to out/j10-069/all106/multimedia/control and the 105 sco-lk DT.
All builds compare imported CRCs with the vendor and target GKI tables.

## JPEG and media clock providers

Both are bench builds. Leave them out of automatic loading.

* build.sh stages the ACK JPEG sources in JPEG_OUT and applies the MT6885
  dual encoder patch there. JPEG_DT selects the merged DT. The check
  compares stock register offsets and rejects crossed encoder port lists.
  Each encoder requires its own clock array, VENC power supplier, DMA
  IOMMU domain, four JPEG port mappings and a runtime-PM LARB supplier.
  The 104 tree lacks LARB7 on M4U0 and LARB8 on M4U1. The old single
  IOMMU entry cannot describe these DMA paths. Hybrid decoder support
  and hardware JPEG operation remain unverified.
* gates/build.sh takes GATES_DT and GATES_OUT. It generates 70 clock gates
  from the stock CAMSYS, RAW, IMG, IPE, VDEC and VENC tables and checks
  34 consumer references. The offline bench-only.dtb requires explicit
  xiaomi,j10-media-gates and xiaomi,top-mux bindings. TOPCKGEN parents
  7, 8, 9, 11, 56 and 57 must exist and consumers must hold their domains
  on. Avoid overlapping the private SENINF clock lease. The missing
  CAMSYS ID 2 is rejected.

## Control transport and VPU image directory

* control/build.sh takes CONTROL_DT and CONTROL_OUT. The private
  /dev/j10-vcu-ipi node implements the 88-byte stock GET and SET messages
  for two independent decoder and encoder queues. j10-vcu-ipi-check
  provides a simulated daemon. See [VCU control](control/README.md)
  for the 106 shared-memory and VDEC/VENC capability query tests.
  The production vpud process, hardware codec queues, DMA and GCE
  submission still require integration.
* vpu/build.sh takes VPU_DT and VPU_OUT. The /dev/j10-vpu-dir client
  j10-vpu-dir-check defaults to validating the three-core DT layout,
  reserved region and PFNs without mapping image data. Keep the optional
  --index path disabled until the LK reservation has been verified on the
  target. That path additionally requires CAP_SYS_RAWIO and reads bounded
  directory metadata. The host tests cover a synthetic three-image header,
  truncations and corrupt records. APUSYS execution and its IOMMUs remain
  separate work.
