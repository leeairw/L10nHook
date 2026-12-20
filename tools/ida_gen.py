import idautils, idaapi, idc
OUT = r"C:\Users\Administrator\WorkBuddy\2026-12-19-08-58-24\tools\ida_gen_report.txt"
L=[]
def w(s):L.append(str(s))
w("=== GenerateA/W and CGUIText::Draw symbols ===")
for ea, nm in idautils.Names():
    low = nm
    if "GenerateW" in low or "GenerateA" in low or ("Draw" in low and "CGUIText" in low):
        w("0x%08X  %s" % (ea, nm))
# xrefs to GenerateW
w("\n=== xrefs to GenerateW entries ===")
for ea, nm in idautils.Names():
    if "GenerateW@CFontsManager" in nm:
        w("GenerateW at 0x%08X, callers:" % ea)
        for x in idautils.XrefsTo(ea,0):
            fn = idc.get_func_name(x.frm) or "?"
            w("  0x%08X %s" % (x.frm, fn))
with open(OUT,"w",encoding="utf-8") as f:f.write("\n".join(L))
print("WROTE",OUT)
idc.Exit(0)
