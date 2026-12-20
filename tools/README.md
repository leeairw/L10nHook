# tools - 辅助工具

## export_extractor.py：从 DLL/EXE 提取导出符号

用于适配新的 Qt 版本 / 新的目标程序：直接从其 Qt DLL 的 PE 导出表提取真实的
导出名，避免手抄 mangled 名出错。纯 Python 标准库实现，无需 `dumpbin` / `pefile`。

需要 Python 3（任意版本）。在仓库根目录运行：

```bash
# 1) 看架构 + 只列项目相关函数导出（默认模式，按函数分组）
python tools/export_extractor.py D:/App/Qt5Core.dll D:/App/Qt5Gui.dll D:/App/Qt5Widgets.dll

# 2) 列出某个 DLL 的全部导出
python tools/export_extractor.py D:/App/Qt5Gui.dll --all

# 3) 自定义正则过滤
python tools/export_extractor.py D:/App/Qt5Widgets.dll --filter 'setText|setTitle'

# 4) 直接生成可粘进 config/L10nHook.ini 的 Candidate 行
python tools/export_extractor.py D:/App/Qt5Gui.dll --ini

# 5) 校验导出名是否真实存在（可跟多个，逐条 OK/MISS；全部存在返回码 0，否则 2）
python tools/export_extractor.py D:/App/Qt5Gui.dll \
    --verify '?setText@QLabel@@QAEXABVQString@@@Z' '?setTitle@QWindow@@QAEXABVQString@@@Z'

# 6) 结果写入文件
python tools/export_extractor.py D:/App/Qt5Core.dll --all --out exports.txt
```

### 典型适配流程

1. 用模式 1 查看目标程序 Qt DLL 中与项目相关的真实导出；
2. 用模式 4 生成候选行，粘进 `config/L10nHook.ini` 对应 `[Hook.*]` 节（放最前优先命中）；
3. 若是 QtCore 的 QString 相关函数，按 `export:` / `pattern:` 语法写入 `[QString.x86]` 或
   `[QString.x64]`（去掉 `Candidate=` 和模块部分，只留导出名，加 `export:` 前缀）；
4. 用模式 5 复核导出名确实存在。

### 新增项目函数时

在 `export_extractor.py` 顶部的 `PROJECT_PATTERNS` 字典里登记新函数的 mangled 名前缀
（正则），默认模式和 `--ini` 模式即可自动识别它。

### 说明

- 工具只读取 DLL 文件，不修改任何文件（除非显式指定 `--out`）。
- 架构识别基于 PE Machine 字段；候选筛选仍需结合目标程序位数选择对应的代理 DLL
  （x86 程序用 `build/bin/ida/x86/` 的 DLL）。
