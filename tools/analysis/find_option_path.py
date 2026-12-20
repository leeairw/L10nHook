# IDAPython: locate which function consumes the Option-screen strings.
import idautils
import idaapi
import idc

OUT = r"C:\Users\Administrator\WorkBuddy\2026-12-19-08-58-24\tools\analysis\option_path.txt"
lines = []
def w(s):
    lines.append(str(s))

TARGETS = {
    0x686A78: "Sound and Music",
    0x686A98: "These settings affect...",
    0x686B60: "Sound on/off",
    0x686CF8: "Sound filters",
    0x6869F0: "Sound and Music(alt?)",
}

w("=== image base / target check ===")
w("imagebase=0x%X" % idaapi.get_imagebase())
for ea in (0x44D290, 0x44D350, 0x44D370):
    w("0x%08X name=%s disasm=%s" % (ea, idc.get_func_name(ea), idc.generate_disasm_line(ea, 0)))

w("\n=== CreateTexture symbols ===")
for ea, name in idautils.Names():
    if "CreateTexture" in name:
        w("0x%08X %s" % (ea, name))

w("\n=== Xrefs to option strings ===")
for va, label in TARGETS.items():
    w("STRING %s @ 0x%08X" % (label, va))
    for x in idautils.XrefsTo(va, 0):
        f = idaapi.get_func(x.frm)
        w("  from 0x%08X func=%s type=%s" % (
            x.frm,
            ("0x%08X %s" % (f.start_ea, idc.get_func_name(f.start_ea))) if f else "?",
            x.type))

w("\n=== Callers of CreateTextureW candidates ===")
for ea in (0x44D290, 0x44D350, 0x44D370):
    w("TARGET 0x%08X %s" % (ea, idc.get_func_name(ea)))
    for x in idautils.XrefsTo(ea, 0):
        f = idaapi.get_func(x.frm)
        w("  from 0x%08X func=%s type=%s" % (
            x.frm,
            ("0x%08X %s" % (f.start_ea, idc.get_func_name(f.start_ea))) if f else "?",
            x.type))

with open(OUT, "w", encoding="utf-8") as f:
    f.write("\n".join(lines))
print("WROTE", OUT, "lines:", len(lines))
idc.Exit(0)
