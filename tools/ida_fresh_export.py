import idautils, idaapi, idc
OUT = r"C:\Users\Administrator\WorkBuddy\2026-12-19-08-58-24\tools\ida_fresh_report.txt"
L=[]
def w(s): L.append(str(s))

w("=== FRESH ANALYSIS of current OrionUO.exe ===")
w("imagebase=0x%X" % idaapi.get_imagebase())
keys = ["CreateTextureW", "CreateTextureA", "GenerateW", "GenerateA",
        "CGUIText", "SetTextParameters"]
for ea, nm in idautils.Names():
    if any(k in nm for k in keys):
        w("0x%08X  %s" % (ea, nm))

w("\n=== CreateTextureW disasm ===")
for ea, nm in idautils.Names():
    if "CreateTextureW@CGUIText" in nm:
        w("FOUND CreateTextureW @ 0x%08X" % ea)
        f = idaapi.get_func(ea)
        if f:
            a = f.start_ea
            for _ in range(12):
                w("  0x%08X  %s" % (a, idc.GetDisasm(a)))
                n = idc.next_head(a)
                if n <= a: break
                a = n
        break

with open(OUT, "w", encoding="utf-8") as fh:
    fh.write("\n".join(L))
print("WROTE", OUT, len(L))
idc.Exit(0)
