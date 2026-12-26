# SPDX-License-Identifier: GPL-2.0-only
"""Extract the bounded Cezanne log from a full expdb image to stdout."""
import re
import sys

with open(sys.argv[1], 'rb') as src:
    src.seek(8 << 20)
    header = src.read(4096)
    match = re.match(rb'CEZANNE-ACK618-LOG1 ([0-9]+)\n', header)
    if not match or not 0 < int(match[1]) <= (4 << 20) - 4096:
        sys.exit('Missing or invalid Cezanne log header')
    data = src.read(int(match[1]))
    if len(data) != int(match[1]):
        sys.exit('Truncated Cezanne log')
    sys.stdout.buffer.write(data)
