"""Leave the original-code port's MEM2 BSS to libogc startup.

RiftWii loads into MEM1 only. Verify crt0 clears this exact range before
omitting the redundant loader request. Fail on an unfamiliar layout.
"""
from pathlib import Path
import struct
import sys


def loader_image(data):
    if len(data) < 256:
        raise ValueError("short DOL")
    words = struct.unpack_from(">57I", data)
    start, size, entry = words[54:]
    end = start + size
    if not 0x90000000 <= start < end <= 0x94000000:
        raise ValueError("expected MEM2 BSS")
    text = False
    for i in range(18):
        off, addr, count = words[i], words[18+i], words[36+i]
        if not count:
            continue
        if not (256 <= off and off + count <= len(data) and
                0x80003f00 <= addr < addr + count <= 0x81700000):
            raise ValueError("section outside loader bounds")
        text |= i < 7 and addr <= entry < addr + count
    if not text or words[36] < 0x64:
        raise ValueError("missing boot code")
    # libogc 3.1.0 loads __sbss_start, zero and __bss_end, subtracts and calls memset.
    clear = (0x3c600000 | start >> 16, 0x60630000 | (start & 65535),
             0x38800000, 0x7c8e23b8, 0x3ca00000 | end >> 16,
             0x60a50000 | (end & 65535), 0x7ca32850)
    code = struct.unpack_from(">8I", data, words[0] + 0x44)
    if code[:7] != clear or code[7] & 0xfc000003 != 0x48000001:
        raise ValueError("unexpected libogc BSS initialization")
    return data[:0xd8] + bytes(8) + data[0xe0:]


if __name__ == "__main__":
    path = Path(sys.argv[1])
    result = loader_image(path.read_bytes())
    tmp = path.with_suffix(".dol.tmp")
    tmp.write_bytes(result)
    tmp.replace(path)
