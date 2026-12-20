import idautils, idaapi, idc
OUT = r"C://Users//Administrator//WorkBuddy//2026-12-19-08-58-24//tools//ida_ctw_report.txt"
L=[]
def w(s):L.append(str(s))
for va in [0x44D370, 0x44D290]:
    w("\n=== FUNC @ 0x%08X ===" % va)
    f=idaapi.get_func(va)
    if f:
        w("start=0x%08X end=0x%08X"%(f.start_ea,f.end_ea))
        a=f.start_ea
        for _ in range(40):
            w("  0x%08X  %s"%(a,idc.GetDisasm(a)))
            n=idc.next_head(a)
            if n<=a:break
            a=n
    else:
        w("NO FUNC")
        a=va
        for _ in range(40):
            w("  0x%08X  %s"%(a,idc.GetDisasm(a)))
            n=idc.next_head(a)
            if n<=a:break
            a=n
with open(OUT,"w",encoding="utf-8") as fh:fh.write("\n".join(L))
print("WROTE",OUT)
idc.Exit(0)
