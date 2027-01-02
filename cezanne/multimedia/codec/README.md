# MT6885 read-only codec capability clients

Run `bash build.sh` and `bash test.sh` here after building ../control.
The default output is `out/j10-069/all106/multimedia/codec` in the J10
workspace. GKI, CONTROL_OUT, CODEC_OUT, J10_STOCK, CODEC_DT and
CODEC_STOCK_DT select alternate build inputs.

The module checks the Cezanne board, both codec nodes and their register
layouts, interrupts, named clocks, LARB, M4U and VCU references. It claims
no platform resources and performs no hardware access. Only the private
0400 misc nodes `/dev/j10-vdec-caps` and `/dev/j10-venc-caps` are created.
A read-only caller with CAP_SYS_ADMIN may issue VIDIOC_ENUM_FMT on a
multiplanar queue or VIDIOC_ENUM_FRAMESIZES at index zero. Each ioctl
requires a working J10 VCU test daemon with shared memory. There is no
automatic loading, codec submission, production video node or DMA path.

Each result comes from a new QUERY_CAP request. The VCU layer validates
the ACK and copies the table. The clients check for changes in daemon
capabilities and perform the 4.14 queue filtering and stepwise enumeration.
The 4.14 decoder sets COMPRESSED on the frame queue and overrides the
maximum with 4096 by 2304 when capability bit 0x10 is clear. Both behaviors
are preserved for comparison. The resulting limits do not prove hardware
support.

The GCC and Clang host tests compare synthetic tables with the original
mtk_vcodec_dec.c and mtk_vcodec_enc.c enumeration routines and pass their
data through the VCU request and reply helpers. The DT tests use the
kernel's libfdt code on in-memory copies. The 4.14 saved tree predates
the Cezanne machine compatible, so it passes the resource checks and
fails the port-specific board guard. No daemon or hardware is exercised.
