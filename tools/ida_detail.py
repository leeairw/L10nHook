import idautils, idaapi, idc

OUT = r"C:\Users\Administrator\WorkBuddy\2026-12-19-08-58-24\tools\ida_detail_report.txt"
lines=[]
def w(s): lines.append(str(s))

targets = [
    ("CreateTextureA", 0x44D290),
    ("CreateTextureW", 0x44D350),
    ("GUIGenericText_CreateTexture", 0x421110),
    ("GUIText_Draw", 0x44D430),
    ("Checkbox_SetTextParams_W", 0x43F0C0),
]

for name, ea in targets:
    w("\n=== %s @ 0x%08X ===" % (name, ea))
    f = idaapi.get_func(ea)
    if f:
        w("func start=0x%08X end=0x%08X" % (f.start_ea, f.end_ea))
        start = f.start_ea
    else:
        w("NO FUNC (maybe thunk/tail)")
        start = ea
    # disasm first 25 instructions
    addr = start
    for _ in range(25):
        dis = idc.GetDisasm(addr)
        w("  0x%08X  %s" % (addr, dis))
        nxt = idc.next_head(addr)
        if nxt <= addr: break
        addr = nxt
    # decompile-ish: xrefs (callers)
    w("  -- callers --")
    c=0
    for x in idautils.XrefsTo(ea, 0):
        fname = idc.get_func_name(x.frm) or "?"
        w("    0x%08X %s" % (x.frm, fname)); c+=1
        if c>=15: w("    ..."); break

# search all names with CreateTextureW / SetTextParameters to get exact demangled names
w("\n=== Names containing CreateTexture / SetTextParameters ===")
for ea, nm in idautils.Names():
    if "CreateTexture" in nm or "SetTextParameters" in nm:
        w("0x%08X  %s" % (ea, nm))

with open(OUT,"w",encoding="utf-8") as fh: fh.write("\n".join(lines))
print("WROTE", OUT, len(lines))
idc.Exit(0)
