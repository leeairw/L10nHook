# -*- coding: utf-8 -*-
"""按行号把 zh_part1/2.txt 的译文配对到 trans_real.txt 原文，生成 done.tsv。"""
import io

REAL = r'tools/analysis/trans_real.txt'
P1 = r'tools/analysis/zh_part1.txt'
P2 = r'tools/analysis/zh_part2.txt'
OUT = r'tools/analysis/done.tsv'

def load_lines(p):
    lines = io.open(p, 'r', encoding='utf-8').read().split('\n')
    while lines and lines[-1] == '':   # 去掉末尾空行
        lines.pop()
    return lines

srcs = load_lines(REAL)
zh1 = load_lines(P1)
zh2 = load_lines(P2)
zh = zh1 + zh2

print('原文行数:', len(srcs), '译文行数:', len(zh))
if len(srcs) != len(zh):
    print('!!! 行数不一致，停止。原文=%d 译文=%d' % (len(srcs), len(zh)))
    # 打印差异位置
    n = min(len(srcs), len(zh))
    for i in range(n):
        pass
    raise SystemExit(1)

def has_cjk(s):
    return any('\u4e00' <= c <= '\u9fff' for c in s)

# 修正已知错误
fixes = {
    'Secure': '固定',
}
for i in range(len(srcs)):
    if srcs[i] in fixes:
        zh[i] = fixes[srcs[i]]
        print('修正:', srcs[i], '->', zh[i])

# 校验：译文应含中文（纯按键名/用户数据除外，允许不含中文）
no_cjk = []
for i in range(len(srcs)):
    if not has_cjk(zh[i]):
        no_cjk.append((i + 1, srcs[i], zh[i]))
print('译文无中文的条目:', len(no_cjk))
for i, s, z in no_cjk[:30]:
    print('  行%d: %s -> %s' % (i, repr(s), repr(z)))

with io.open(OUT, 'w', encoding='utf-8', newline='') as f:
    for s, z in zip(srcs, zh):
        f.write(s + '\t' + z + '\r\n')
print('已生成:', OUT, '条目:', len(srcs))
