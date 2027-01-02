# Cezanne VCU control transport

The 105 bench driver could pass GET/SET messages between kernel clients
and a test daemon. A 4.14 QUERY_CAP reply contains an address for a
separate table. The 106 build adds that shared area and decodes the
four queries used by the codec drivers.

| Stock protocol | Decoder | Encoder |
| --- | --- | --- |
| Common IPI | 1 | 14 |
| Query / reply | 0xa006 / 0xb006 | 0xc004 / 0xd004 |
| Formats / frame sizes | 8 / 9 | 0 / 1 |
| Maximum table entries | 128 | 64 |

The private /dev/j10-vcu-ipi node remains single-open, mode 0600,
CAP_SYS_ADMIN only. Its two fixed mmap offsets come from the 4.14
mtk_vcu.c MAP_SHMEM_ALLOC_BASE and MAP_SHMEM_COMMIT_BASE definitions.
Both map the same zeroed 512 KiB vmalloc buffer for this open file.
A commit must fit the 32-bit address range used by the ACK. Closing it
invalidates the address. The module does not map hardware or physical
addresses. It makes no changes to the boot module list.

Kernel clients call j10_vcu_query() with a caller-owned struct j10_query
and set codec and table. The private J10_VCU_QUERY ioctl exercises the
same path. The AP address fields contain only echo tokens. The driver
checks the opcode, token pair, codec lane, table ID, result and whole
table extent, then copies a snapshot. On success count bounds the usable
entries. Data after the first empty record is cleared. Discard the
result on error. Stock header layouts and enums are tested directly
against drivers/media/platform/mtk-vcodec in the 4.14 checkout.

Run bash build.sh here. CONTROL_DT, CONTROL_OUT, J10_STOCK, GKI and
AARCH64_CC override the defaults. GCC and Clang run UBSan tests on
the host. The ARM64 compiler checks both stock layouts and builds
j10-vcu-ipi-check. The kernel build checks the import list against
both symbol tables and the Android KMI.

The ARM64 client uses a simulated daemon to test both lanes, DMEM
aliasing, all four query types and unmap handling. It requires an
authorized target test and a free low virtual address range. It has
only been compiled. Production vpud discovery, the Android service,
codec power, IOMMUs, DMA, GCE and actual video streams remain untested.
Do not add this private endpoint to automatic loading.
