# MT6885 HiFi3 and VOW transport

Use ./build.sh with the same 4.14 checkout as peripherals. The build consumes
stock adsp_reserved_mem.h, audio_task.h, vow_hw.h and scp_mbox_layout.h.
GKI defaults to ~/cannon/gki-6.18.39. AUDIO_DSP_OUT defaults to
../../../out/j10-069/all105/audio-dsp. SCP_SYMVERS selects the matching
j10-scp-memory export table (sensors082/build/Module.symvers by default).
The script verifies KMI membership and both CRC tables plus local imports.

No DT changes are needed with the bt104 tree. Load j10-adsp-memory.ko
before j10-audio-ipi.ko. Separately, load the existing j10-scp-memory.ko
before j10-vow-ipi.ko. The modules validate the board and only map their
resources on load. They neither turn on a DSP nor request its interrupts.

- The memory module uses of_reserved_mem_lookup on a dynamic no-map
  allocation. The pre-LK tree pairs 0x1000000 bytes with 0x5c0000 audio
  bytes. LK changes these to 0x9c0000 and 0x575000 on both the captured
  4.14 boot and the first 105 boot. Crossed pairs are rejected. The
  0x440800 fixed prefix is identical. It exports the stock three adsp_get_reserve_mem_*
  queries for ten blocks (0xa00800 bytes before LK or 0x9b5800 live), in original order.
- The audio transport uses 16-byte queue headers and 16 to 240 byte
  audio messages. It dispatches 19 scenes across the two HiFi3 cores
  and rejects unsupported CM4 tasks and DMA. Send returns 0 on submission,
  receive returns the positive audio message length. -ENOMSG leaves
  non-audio messages for the core handler.
- SCP1 mailbox zero uses VOW v02, separate from ADSP. Send returns 0 on
  submission. Receive returns a positive pin mask (ACK bit 5, event bit 6).
  Only the owner may clear SPM and acknowledge consumed pins, in that order.
  The SCP owner currently services mailboxes 1 through 4 only.

The power and IRQ owners must bring their cores to READY, serialize TX and
ACK transactions and stop callers before power-down. The receive functions
copy snapshots without acknowledging interrupts. Sending requires process
context. No userspace endpoint is registered. Remaining work includes
power, firmware, IRQ and SPM handoff, a DMA allocator, HAL queues and VOW
model management. Secure register setup and EMI protection are untouched.

Run ./test.sh [merged.dtb] to exercise the actual transfer functions using
simulated word-wide MMIO and GCC/Clang with UBSan. Tests cover all 256
scene values and 4,275 round trips on supported routes, VOW ACK and event
delivery, size limits and the live-tree format. This is host validation.
