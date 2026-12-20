#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
export_extractor.py - 从 PE 文件(DLL/EXE)提取导出符号，用于 L10nHook 候选适配。

纯 Python 标准库实现，不依赖 dumpbin / pefile 等外部工具。

用法示例：
  # 列出 DLL 的架构信息和全部导出
  python tools/export_extractor.py D:/App/Qt5Gui.dll --all

  # 只列出与 L10nHook 项目相关的函数导出（默认，按函数分组）
  python tools/export_extractor.py D:/App/Qt5Core.dll D:/App/Qt5Gui.dll

  # 用自定义正则过滤导出名
  python tools/export_extractor.py D:/App/Qt5Widgets.dll --filter 'setText|setTitle'

  # 生成可直接粘进 L10nHook.ini 的候选行（项目相关，模块名取 DLL 文件名）
  python tools/export_extractor.py D:/App/Qt5Gui.dll --ini

  # 校验某些导出名是否真实存在（逐条 OK/MISS）
  python tools/export_extractor.py D:/App/Qt5Gui.dll --verify '?setText@QLabel@@QAEXABVQString@@@Z'

  # 把全部导出写入文件（供其他脚本处理）
  python tools/export_extractor.py D:/App/Qt5Core.dll --all --out exports.txt
"""

import argparse
import os
import re
import struct
import sys

# 项目 Hook / QString ABI 涉及的函数 mangled 名前缀。
# 新增项目函数时，在此登记其符号前缀即可被 --project / --ini 模式识别。
PROJECT_PATTERNS = {
    "QString.ctor": r"^\?\?0QString@",
    "QString.dtor": r"^\?\?1QString@",
    "QString.utf16": r"^\?utf16@QString@",
    "QString.size": r"^\?size@QString@",
    "QLabel.setText": r"^\?setText@QLabel@",
    "QListWidgetItem.setText": r"^\?setText@QListWidgetItem@",
    "QTreeWidgetItem.setText": r"^\?setText@QTreeWidgetItem@",
    "QWindow.setTitle": r"^\?setTitle@QWindow@",
    "QPainter.drawText": r"^\?drawText@QPainter@",
    "QFileDialog.getOpenFileName": r"^\?getOpenFileName@QFileDialog@",
    "QFileDialog.getExistingDirectory": r"^\?getExistingDirectory@QFileDialog@",
    "QFontMetrics.size": r"^\?size@QFontMetrics@",
}

MACHINE = {0x14C: "x86", 0x8664: "x64", 0xAA64: "arm64"}
PE_KIND = {0x10B: "PE32", 0x20B: "PE32+"}


def _rva_to_offset(rva, sections, size):
    for va, vsize, raw_ptr, raw_size in sections:
        if va <= rva < va + max(vsize, raw_size):
            delta = rva - va
            if delta < raw_size:
                off = raw_ptr + delta
                return off if off < size else None
    return None


def _read_cstr(data, offset):
    if offset is None or offset < 0 or offset >= len(data):
        return None
    end = data.find(b"\x00", offset)
    if end < 0:
        end = len(data)
    raw = data[offset:end]
    return raw.decode("ascii", errors="replace") if raw else None


def parse_pe(path):
    """返回 (arch, pe_kind, export_names)。"""
    with open(path, "rb") as f:
        data = f.read()

    if data[:2] != b"MZ":
        raise ValueError("不是有效的 PE 文件（缺少 MZ 头）")
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    if e_lfanew + 4 > len(data) or data[e_lfanew:e_lfanew + 4] != b"PE\x00\x00":
        raise ValueError("不是有效的 PE 文件（缺少 PE 签名）")

    coff = e_lfanew + 4
    machine = struct.unpack_from("<H", data, coff)[0]
    num_sections = struct.unpack_from("<H", data, coff + 2)[0]
    opt_size = struct.unpack_from("<H", data, coff + 16)[0]
    opt = coff + 20
    magic = struct.unpack_from("<H", data, opt)[0]

    dd_offset = opt + (96 if magic == 0x10B else 112)
    export_rva, export_size = struct.unpack_from("<II", data, dd_offset)

    sec_table = opt + opt_size
    sections = []
    for i in range(num_sections):
        s = sec_table + i * 40
        if s + 40 > len(data):
            break
        vsize = struct.unpack_from("<I", data, s + 8)[0]
        va = struct.unpack_from("<I", data, s + 12)[0]
        raw_size = struct.unpack_from("<I", data, s + 16)[0]
        raw_ptr = struct.unpack_from("<I", data, s + 20)[0]
        sections.append((va, vsize, raw_ptr, raw_size))

    names = []
    if export_rva and export_size:
        exp_off = _rva_to_offset(export_rva, sections, len(data))
        if exp_off is None:
            raise ValueError("导出表 RVA 无法映射到文件偏移")
        fields = struct.unpack_from("<IIHHIIIIIII", data, exp_off)
        num_names = fields[7]
        addr_names = fields[9]
        names_off = _rva_to_offset(addr_names, sections, len(data))
        if names_off is not None:
            for i in range(num_names):
                name_rva = struct.unpack_from("<I", data, names_off + i * 4)[0]
                name = _read_cstr(data, _rva_to_offset(name_rva, sections, len(data)))
                if name:
                    names.append(name)

    return MACHINE.get(machine, hex(machine)), PE_KIND.get(magic, hex(magic)), names


def project_hits(names):
    """按 PROJECT_PATTERNS 分组返回 {label: [name, ...]}，只保留有命中的组。"""
    result = {}
    for label, pattern in PROJECT_PATTERNS.items():
        rx = re.compile(pattern)
        hits = [n for n in names if rx.match(n)]
        if hits:
            result[label] = hits
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="从 PE 文件提取导出符号（L10nHook 候选适配工具）",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="默认模式列出项目相关函数导出；详见脚本头部注释。",
    )
    parser.add_argument("dlls", nargs="+", help="一个或多个 DLL/EXE 路径")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--all", action="store_true", help="列出全部导出")
    mode.add_argument("--project", action="store_true", help="只列项目相关函数（默认）")
    mode.add_argument("--filter", metavar="REGEX", help="用正则过滤导出名")
    mode.add_argument("--verify", metavar="NAME", action="append", nargs="+", default=[],
                      help="校验导出名是否存在（可跟多个，也可重复指定）")
    mode.add_argument("--ini", action="store_true",
                      help="输出可粘进 L10nHook.ini 的 Candidate 行（项目相关）")
    parser.add_argument("--out", metavar="FILE", help="结果写入文件（默认输出到屏幕）")
    args = parser.parse_args(argv)

    lines = []
    all_verified = True

    for path in args.dlls:
        if not os.path.isfile(path):
            lines.append("!! 文件不存在: " + path)
            all_verified = False
            continue
        try:
            arch, kind, names = parse_pe(path)
        except Exception as exc:  # noqa: BLE001 - 工具层需展示所有解析错误
            lines.append("!! 解析失败: {} ({})".format(path, exc))
            all_verified = False
            continue

        module = os.path.basename(path)
        header = "MODULE: {}  [{} / {}]  exports={}".format(module, arch, kind, len(names))
        lines.append("=" * 72)
        lines.append(header)

        if args.verify:
            name_set = set(names)
            for expected in [n for group in args.verify for n in group]:
                found = expected in name_set
                all_verified = all_verified and found
                lines.append("[{}] {}".format("OK  " if found else "MISS", expected))
            continue

        if args.all:
            for n in names:
                lines.append(n)
            continue

        if args.filter:
            rx = re.compile(args.filter)
            hits = [n for n in names if rx.search(n)]
            lines.append("-- filter={!r}  hits={} --".format(args.filter, len(hits)))
            lines.extend(hits)
            continue

        # 默认 --project / --ini
        hits = project_hits(names)
        if args.ini:
            lines.append("-- 可粘贴到 L10nHook.ini 的候选行 --")
            for label, group in hits.items():
                lines.append("; {}".format(label))
                for n in group:
                    lines.append("Candidate={}|{}".format(module, n))
        else:
            for label, group in hits.items():
                lines.append("")
                lines.append("[{}]  hits={}".format(label, len(group)))
                lines.extend("  " + n for n in group)

    text = "\n".join(lines) + "\n"
    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            f.write(text)
        print("已写入:", os.path.abspath(args.out))
    else:
        sys.stdout.write(text)

    if args.verify:
        print("ALL_VERIFIED:", all_verified)
        return 0 if all_verified else 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
