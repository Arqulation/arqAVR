#!/bin/sh
# decode.sh AVRTEST: which instruction the core takes each of the 65536 opcodes for, against binutils'
# disassembler (binutils-avr).
set -e
dir=$(mktemp -d)
trap 'rm -r "$dir"' EXIT
"$1" ops > "$dir/ours"
python3 -I - "$dir" <<'P'
import re, struct, subprocess, sys
d = sys.argv[1]
with open(d + "/all.bin", "wb") as f:
    for op in range(0x10000):
        f.write(struct.pack("<HH", op, 0))
text = subprocess.run(["avr-objdump", "-D", "-z", "-b", "binary", "-m", "avr:5", d + "/all.bin"], capture_output=True, text=True, check=True).stdout
theirs = {}
for line in text.splitlines():
    m = re.match(r"\s*([0-9a-f]+):\t([0-9a-f ]+)\t(\S+)\s*([^;]*)", line)
    if m and int(m[1], 16) % 4 == 0:
        theirs[int(m[1], 16) // 4] = (m[3], m[4].strip())
flag = "cznvshti"
special = {"lsl": "ADD", "rol": "ADC", "tst": "AND", "clr": "EOR", "ser": "LDI", "sbr": "ORI", "cbr": "ANDI", ".word": "RESERVED",
    "brcs": "BRBS", "breq": "BRBS", "brmi": "BRBS", "brvs": "BRBS", "brlt": "BRBS", "brhs": "BRBS", "brts": "BRBS", "brie": "BRBS", "brlo": "BRBS",
    "brcc": "BRBC", "brne": "BRBC", "brpl": "BRBC", "brvc": "BRBC", "brge": "BRBC", "brhc": "BRBC", "brtc": "BRBC", "brid": "BRBC", "brsh": "BRBC"}
# In the manual for the XMEGA only
xmega = {"xch", "las", "lac", "lat", "des"}
def name(op, args):
    if op in xmega or (op, args) == ("spm", "Z+"): return "RESERVED"
    if op in special: return special[op]
    if len(op) == 3 and op[:2] in ("se", "cl") and op[2] in flag: return "BSET" if op[0] == "s" else "BCLR"
    if op in ("ld", "ldd", "st", "std"):
        p = args.split(",")[1 if op[0] == "l" else 0].strip()
        r = p.strip("+-0123456789")
        r = p.replace("-", "")[0]
        kind = "D" if p[0] == "-" else "I" if p.endswith("+") else ""
        if not kind and r != "X": return op[:2].upper() + "D" + r
        return op[:2].upper() + r + kind
    if op in ("lpm", "elpm") and args: return op.upper() + ("ZI" if args.endswith("+") else "Z")
    return op.upper()
bad = 0
for line in open(d + "/ours"):
    op, ours = line.split()
    t = theirs.get(int(op, 16))
    want = name(*t) if t else "missing"
    if ours != want:
        bad += 1
        if bad <= 25: print(op, "ours", ours, "binutils", t)
print("65536 opcodes,", bad, "differ")
sys.exit(bad != 0)
P
