# J10 AW8697 validation

The J10 driver uses the waveform ID for RAM lookups. Overlay child
order differs between the merged host DT and the live tree. Use the
following commands from the modules checkout to exercise both orders,
invalid IDs and the interrupted upload wait with GCC and Clang.

```sh
python3 cezanne/haptic/test.py /path/to/merged.dtb
aarch64-linux-gnu-gcc -Wall -Werror -O2 -static cezanne/haptic/ff-probe.c -o /tmp/ff-probe
```

On a J10 with access to the haptic input device, run the static probe
while vibration is idle. It uploads and erases RAM effects 4 and 5,
without playing them. Both 089 and 090 returned 28 ms and 20 ms
respectively. Signal interruption was tested on the host only.
