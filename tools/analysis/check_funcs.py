import idautils, idaapi, idc
OUT=r"C:\Users\Administrator\WorkBuddy\2026-12-19-08-58-24\tools\analysis\funcs.txt"
lines=[]
def w(s): lines.append(str(s))
for ea in [0x4269C0,0x44F260,0x44EF90,0x44E3B0,0x44EB00,0x4405D0,0x44F260,0x44D370,0x44D350,0x4A6ADD,0x4A6AE9]:
    f=idaapi.get_func(ea)
    w("0x%08X name=%s func=%s"%(ea,idc.get_func_name(ea),("0x%08X %s"%(f.start_ea,idc.get_func_name(f.start_ea))) if f else "?"))
    for i in range(3):
        w("   +%d %s"%(i, idc.generate_disasm_line(ea+i,0)))
with open(OUT,'w',encoding='utf-8') as f: f.write("\n".join(lines))
print("WROTE",OUT)
idc.Exit(0)
