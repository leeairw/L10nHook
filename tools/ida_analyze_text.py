# IDA Python script: locate UO text rendering functions and string-table xrefs.
# Run: idat.exe -A -S<this script> OrionUO.exe.idb
import idautils
import idaapi
import idc

OUT = r"C:\Users\Administrator\WorkBuddy\2026-12-19-08-58-24\tools\ida_text_report.txt"

# Runtime VAs of known strings (ImageBase 0x400000)
TARGETS = {
    0x686A78: "Sound and Music",
    0x686A98: "These settings...",
    0x686B60: "Sound on/off",
    0x686CF8: "Sound filters",
}

lines = []
def w(s):
    lines.append(str(s))

w("=== IDA text/xref analysis ===\n")

# 1) Function names containing text/draw/render/ascii/unicode
w("--- Function symbols matching text/draw/render/ascii/unicode ---")
count = 0
for ea, name in idautils.Names():
    low = name.lower()
    if any(k in low for k in ("text", "draw", "render", "ascii", "unicode", "font")):
        w("0x%08X  %s" % (ea, name))
        count += 1
        if count > 400:
            w("... (truncated)")
            break

# 2) Xrefs to target strings
w("\n--- Xrefs to string-table targets ---")
for va, label in TARGETS.items():
    w("STRING %s @ 0x%08X" % (label, va))
    for xref in idautils.XrefsTo(va, 0):
        f = idaapi.get_func(xref.frm)
        fname = idc.get_func_name(xref.frm) or "<no name>"
        w("  xref from 0x%08X (%s) type=%s func=%s" % (
            xref.frm, fname, xref.type,
            ("0x%08X %s" % (f.start_ea, idc.get_func_name(f.start_ea))) if f else "?" ))

# 3) Callers of the first string consumer 0x4269C0
w("\n--- Callers of 0x4269C0 (first string consumer) ---")
for xref in idautils.XrefsTo(0x4269C0, 0):
    f = idaapi.get_func(xref.frm)
    fname = idc.get_func_name(xref.frm) or "<no name>"
    w("  called from 0x%08X func=0x%08X %s" % (
        xref.frm, f.start_ea if f else 0, fname))

with open(OUT, "w", encoding="utf-8") as f:
    f.write("\n".join(lines))

print("WROTE", OUT, "lines:", len(lines))
idc.Exit(0)
