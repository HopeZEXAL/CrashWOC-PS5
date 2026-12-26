"""nacp.py <control.nacp>: nacptool's defaults, less what a title without accounts must not ask for."""
import sys
p = sys.argv[1]
d = bytearray(open(p, "rb").read())
d[0x3025] = 0                              # no user picker at the start
d[0x302C:0x3030] = (1).to_bytes(4, "little")  # one icon, the American English one
d[0x3080:0x30A0] = bytes(0x20)             # no save data: saves are on the SD card
d[0x30F1] = 0                              # the logo goes by itself
open(p, "wb").write(d)
