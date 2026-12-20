import idautils, idaapi, idc
OUT=r"C:\Users\Administrator\WorkBuddy\2026-12-19-08-58-24\tools\analysis\funcs2.txt"
lines=[]
for ea in [0x53FED0,0x44F260,0x4269C0,0x5427C0,0x541A20,0x540010,0x425A60,0x63C394,0x53EBC0,0x544480,0x53D200]:
    f=idaapi.get_func(ea)
    lines.append("0x%08X name=%s func=%s"%(ea,idc.get_func_name(ea),("0x%08X %s"%(f.start_ea,idc.get_func_name(f.start_ea))) if f else "?"))
open(OUT,'w',encoding='utf-8').write("\n".join(lines))
print("WROTE",OUT)
idc.Exit(0)
