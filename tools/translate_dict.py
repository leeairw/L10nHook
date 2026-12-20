# -*- coding: utf-8 -*-
"""
字典自动翻译辅助工具（翻译由 WorkBuddy 完成，本工具负责提取/合并/校验）。

工作流程：
  1. extract : 从字典里挑出"未翻译"条目（原文=译文且含英文字母），
               排除技术字符串（路径/URL/语言代码/版本号/地图代号等），
               导出成待翻译清单 pending.tsv（每行：原文<TAB>原文 占位）。
  2. 把 pending.tsv 交给 WorkBuddy 翻译成 done.tsv（每行：原文<TAB>译文）。
  3. apply   : 读取 done.tsv，把译文合并回字典；原文必须与字典精确匹配，
               保持 UTF-8 无 BOM、tab 分隔、CRLF 换行。已翻译条目不受影响。
  4. stats   : 统计字典翻译完成度。

用法：
  python tools/translate_dict.py extract  [字典路径] [输出pending.tsv]
  python tools/translate_dict.py apply    [字典路径] [译文done.tsv]
  python tools/translate_dict.py stats    [字典路径]

默认字典路径：D:/Orion Launcherx86/Dictionaries/translations.txt
"""
import sys
import re

DEFAULT_DICT = r'D:/Orion Launcherx86/Dictionaries/translations.txt'


def has_cjk(s):
    return any('\u4e00' <= c <= '\u9fff' for c in s)


def is_technical(s):
    """判定为"不该翻译"的技术字符串。"""
    t = s.strip()
    if re.match(r'^[A-Za-z]:[\\/]', t): return True          # 盘符路径
    if re.match(r'^[a-z]+://', t): return True               # URL
    if t.startswith('http') or t.startswith('www.'): return True
    if re.match(r'^[A-Z]{2,4}$', t): return True             # 语言代码/缩写
    if re.match(r'^Map\d+$', t): return True                 # 地图代号
    if re.match(r'^\([\w]+\)$', t): return True              # (Felucca) 等
    if re.match(r'^[\d\.\s,:xX]+$', t): return True          # 纯数字
    if re.match(r'^\*', t) and '.' in t: return True         # *.exe
    if '©' in t or '®' in t: return True                     # 版权行
    if re.search(r'\b\d+\.\d+\.\d+', t): return True         # 版本号
    if re.match(r'^[A-Za-z0-9_./:\\-]+$', t) and ('/' in t or '\\' in t or '.' in t):
        return True                                           # 路径/文件名
    if re.match(r'^&\w', t): return True                     # &Yes 快捷键
    return False


def read_dict(path):
    raw = open(path, 'rb').read()
    text = raw.decode('utf-8')
    lines = text.split('\r\n') if '\r\n' in text else text.split('\n')
    return lines


def write_dict(path, lines):
    with open(path, 'wb') as f:
        f.write('\r\n'.join(lines).encode('utf-8'))


def extract(path, out):
    lines = read_dict(path)
    pending = []
    seen = set()
    for ln in lines:
        if not ln.strip() or ln.startswith(';') or '\t' not in ln:
            continue
        src, dst = ln.split('\t', 1)
        if src == dst and re.search(r'[A-Za-z]{2}', src) and not has_cjk(src) and not is_technical(src):
            if src not in seen:
                seen.add(src)
                pending.append(src)
    with open(out, 'wb') as f:
        for s in pending:
            f.write((s + '\t' + s + '\r\n').encode('utf-8'))
    print('[extract] 待翻译条目:', len(pending))
    print('[extract] 输出:', out)
    print('[extract] 下一步：把此文件交给 WorkBuddy 翻译成 done.tsv，再运行 apply')


def apply(path, done):
    lines = read_dict(path)
    # 读取译文
    mapping = {}
    for ln in read_dict(done):
        if not ln.strip() or '\t' not in ln:
            continue
        src, dst = ln.split('\t', 1)
        if src and dst and src != dst:
            mapping[src] = dst
    print('[apply] 译文条目:', len(mapping))

    changed = 0
    missing = []
    used = set()
    out_lines = []
    for ln in lines:
        if not ln.strip() or ln.startswith(';') or '\t' not in ln:
            out_lines.append(ln)
            continue
        src, dst = ln.split('\t', 1)
        if src == dst and src in mapping:
            new = mapping[src]
            if not has_cjk(new):
                missing.append((src, '译文无中文'))
                out_lines.append(ln)
                continue
            out_lines.append(src + '\t' + new)
            used.add(src)
            changed += 1
        else:
            out_lines.append(ln)

    unused = [s for s in mapping if s not in used]
    if unused:
        print('[apply] 警告：以下译文原文未在字典中精确匹配（未应用）:', len(unused))
        for s in unused[:20]:
            print('   ', repr(s))
    if missing:
        print('[apply] 警告：以下译文无中文（未应用）:', len(missing))
        for s, why in missing[:20]:
            print('   ', repr(s), why)

    write_dict(path, out_lines)
    print('[apply] 已应用译文:', changed)
    print('[apply] 字典已写回:', path)


def stats(path):
    lines = read_dict(path)
    total = translated = untrans = tech = 0
    for ln in lines:
        if not ln.strip() or ln.startswith(';') or '\t' not in ln:
            continue
        total += 1
        src, dst = ln.split('\t', 1)
        if has_cjk(dst):
            translated += 1
        elif src == dst:
            untrans += 1
    print('[stats] 词条总数:', total)
    print('[stats] 已翻译(含中文):', translated)
    print('[stats] 未翻译(原文=译文):', untrans)
    print('[stats] 完成度: %.1f%%' % (100.0 * translated / total if total else 0))


if __name__ == '__main__':
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(0)
    cmd = sys.argv[1].lower()
    dict_path = sys.argv[2] if len(sys.argv) > 2 else DEFAULT_DICT
    if cmd == 'extract':
        out = sys.argv[3] if len(sys.argv) > 3 else 'tools/analysis/pending.tsv'
        extract(dict_path, out)
    elif cmd == 'apply':
        if len(sys.argv) < 4:
            print('apply 需要译文文件路径'); sys.exit(1)
        apply(dict_path, sys.argv[3])
    elif cmd == 'stats':
        stats(dict_path)
    else:
        print('未知命令:', cmd)
