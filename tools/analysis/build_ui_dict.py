# -*- coding: utf-8 -*-
"""校验 full_dict.tsv 的原文是否精确存在于 exe 字符串表，并生成 orion_ui.txt。"""
import io

EXE_STRINGS = r'C:/Users/Administrator/WorkBuddy/2026-12-19-08-58-24/tools/analysis/exe_ui_strings.txt'
TSV = r'C:/Users/Administrator/WorkBuddy/2026-12-19-08-58-24/tools/analysis/full_dict.tsv'
OUT = r'C:/Users/Administrator/WorkBuddy/2026-12-19-08-58-24/config/orion_ui.txt'

exe_set = set()
for line in io.open(EXE_STRINGS, 'r', encoding='utf-8').read().split('\n'):
    exe_set.add(line)

entries = []
bad = []
for lineno, line in enumerate(io.open(TSV, 'r', encoding='utf-8').read().split('\n'), 1):
    if not line.strip():
        continue
    if '\t' not in line:
        bad.append((lineno, '无TAB', line))
        continue
    src, dst = line.split('\t', 1)
    if src not in exe_set:
        bad.append((lineno, '原文不在exe表', repr(src)))
        continue
    entries.append((src, dst))

print('校验通过条目:', len(entries))
if bad:
    print('!!! 问题条目', len(bad))
    for b in bad:
        print('  ', b)

# 去重（按原文，保留首次）
seen = set()
final = []
for src, dst in entries:
    if src in seen:
        continue
    seen.add(src)
    final.append((src, dst))

# 写出：UTF-8 无 BOM，CRLF，tab 分隔
with io.open(OUT, 'w', encoding='utf-8', newline='') as f:
    for src, dst in final:
        f.write(src + '\t' + dst + '\r\n')

print('最终字典条目:', len(final))
print('输出:', OUT)
