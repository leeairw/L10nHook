> **重要：本 DLL 必须静态链接 CRT（/MT）**。
> `CMakeLists.txt` 已全局设置 `CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`，不要改回 `/MD`。
> 原因：代理 DLL 会被注入到第三方进程（如 OrionLauncher.exe），这些程序目录常自带旧版
> `MSVCP140.dll`（如 14.12/VS2017）。若用 `/MD` 动态链接 CRT，会加载到该旧版本，
> `std::mutex` / `thread_local` 等 CRT 结构跨版本 ABI 不兼容，导致初始化阶段 0xC0000005
> 崩溃（进程启动后瞬间消失）。静态链接后产物只依赖 USER32/KERNEL32，与目标进程 CRT 隔离。
> 验证方法：`dumpbin /dependents version.dll`，不应出现 MSVCP140 / VCRUNTIME140。
> 
> **重要：多代理 DLL 必须有进程内单例守卫**。
> `version.dll` 与 `winmm.dll` 各自编译了完整 Hook 代码。若目标程序同时加载两者，
> 会出现两个初始化线程并发对同一批 Qt 函数重复 `DetourAttach`，破坏函数入口与 Detours
> 事务状态，导致确定性 0xC0000005 崩溃。`dllmain.cpp::Initialize()` 已用带 PID 的命名
> Mutex（`Local\L10nHook_InitGuard_<pid>`）保证只有一个代理安装 Hook，另一个仅作 API 转发。
> 新增代理 DLL 时务必复用该守卫。

1、在 Visual Studio 中打开‌：

​    关闭当前解决方案。
​    使用 ‌“文件” -> “打开” -> “文件夹”‌ 打开项目根目录。
​    Visual Studio 会自动检测到 CMakePresets.json。
​    在顶部工具栏的配置下拉菜单中，你现在应该能看到 ‌x64-debug‌ 和 ‌Win32 (x86) Debug‌ 两个选项。
​    选择所需架构，VS 会自动运行 CMake 配置，生成所需构建环境。

2、使用对应架构的批处理可以生成VS解决方案

3、使用 Ninja、MinGW Makefiles 等非 IDE 生成器编译x86架构

方案 A：使用 Visual Studio 开发者命令提示符

在开始菜单中找到 ‌"x86 Native Tools Command Prompt for VS 20xx"‌ 并打开。
在该命令行窗口中执行：

```bat
mkdir build
cd build
cmake -G "Ninja" ..  # 或者 -G "NMake Makefiles"
cmake --build . --config Release
```

---

## 4（重构版）. 配置与外部扩展

> 本版本为重构版：**配置全部走文件，不依赖注册表**；Hook 采用声明式注册表，
> 新增/适配 Qt 函数 Hook 无需改动多处代码。

构建产物在 `build/bin/ida/x64/`（x86 在 `x86/`），包含：
`version.dll` / `winmm.dll`（代理 DLL）、`L10nHook.ini`（默认配置，自动复制）、
以及首次运行自动创建的 `Dictionaries/translations.txt`（翻译字典）。

把代理 DLL 与 `L10nHook.ini` 一起放到 IDA 主程序目录即可。
`L10nHook.ini` 为可选文件，缺失时全部使用内置默认值（内置表与配置文件内容一致），
UTF-8 编码，必须与 DLL 同目录。完整配置项说明见 `config/L10nHook.ini` 注释。主要项：

| 节 | 键 | 说明 |
|---|---|---|
| General | Enabled | 总开关 |
| General | ProcessFilter / AllowedProcesses | 进程过滤及允许列表（默认 ida.exe,ida64.exe） |
| General | AsyncInit | 独立线程初始化，避免阻塞加载锁 |
| General | DebugLog | 旧版日志总开关（兼容保留，等价于 Logging.Enabled）；建议改用 [Logging] |
| Logging | Enabled / Level | 日志总开关 / 最低级别（Off/Error/Warning/Info/Debug/Trace） |
| Logging | ToFile / ToDebugView / File / MaxFileBytes | 写文件 / 输出 DebugView / 文件名 / 大小上限 |
| Qt | CoreModule | QtCore 模块名，留空自动检测 Qt6/Qt5 |
| QString.x64 / QString.x86 | Constructor / Destructor / Utf16 / Size | QString ABI 解析候选，按编译架构读取对应节 |
| Translation | Dictionary | 字典路径，相对 DLL 目录 |
| Translation | FilterChineseSourceWrites / WriteUntranslated | 中文源过滤 / 新词自动追加 |

### 导出候选：全部在配置文件中，程序自动探测

`L10nHook.ini` 已列出全部已知的 9 个 Hook、32 条 Qt5/Qt6 导出候选。
每个 `[Hook.<逻辑名>]` 对应一个 Hooked 函数；程序启动时按书写顺序逐条尝试
「加载模块 → `GetProcAddress`」，哪个导出真实存在就 Hook 上去，其余自动跳过，
全部不存在则该 Hook 跳过。因此：

- **适配新 Qt 版本 / 新增候选**：只改 INI（`Candidate=模块|导出名`），不改代码、不重编译。
- **候选为主来源**：只要 INI 中写了 `Candidate=`，就以 INI 为准；代码里的内置表仅作
  配置文件缺失时的兜底，两者内容目前一致。
- **改名/自定义 Qt 库**：模块名不含 Qt5/Qt6 也能被直接探测（标准 Qt 模块仍按主版本筛选）。
- 日志开着（`DebugLog=true`）时可在 DebugView 看到每条候选的探测结果。

### QString ABI 解析候选：也已外置到配置

QString 的构造 / 析构 / `utf16` / `size` 四个函数的定位候选，原先硬编码在
`common/src/QStringBridge.cpp`，现在同样列在 INI 中：

- `[QString.x64]`：17 条（4 构造导出 + 1 特征码、2 析构导出 + 2 特征码、
  2 个 utf16 导出 + 1 特征码、4 个 size 导出 + 1 特征码）
- `[QString.x86]`：8 条（4 类各 2 条导出名）

程序按当前编译架构读取对应节，每个类别按顺序尝试、命中即用。每条语法：

```ini
Constructor=export:??0QString@@QEAA@PEBVQChar@@_J@Z   ; 导出名精确匹配（export: 可省略）
Constructor=pattern:48 8B 41 10 C3                     ; 特征码搜索，? 为通配字节
Constructor=pattern@0x10:48 8B 41 10 C3                ; 命中后再偏移 0x10（支持十进制）
```

适配新的 Qt 版本 / 自定义 Qt 库时，在这里增删一行即可，无需改 `QStringBridge.cpp`。
某类别在配置里一行都不写时，回退到代码内置表（内容与 INI 一致）。

### 针对具体程序适配（实测导出优先）

配置中的每个 Hook 节都已前置一组**从目标程序 Qt5 DLL 的 PE 导出表实测提取**的
x86 导出（`Orion Launcherx86` 下的 `Qt5Core.dll` / `Qt5Gui.dll` / `Qt5Widgets.dll`，
官方 Qt5 无 `QT` 命名空间构建）。这些导出名带 `;` 注释标记，排在候选列表最前，
探测时优先命中；原有 Qt5/Qt6 x64 候选仍保留以兼容其他架构/版本。QString 的
ctor/dtor/utf16/size 在 `[QString.x86]` 中的无命名空间版本即对应这批 DLL。

需要适配其他程序时，用同样方式从其 Qt DLL 导出表提取真实导出名，加入相应节即可。

### x86 调用约定（__thiscall）修复 — 崩溃问题的根因

**现象**：x86 程序（如 Orion Launcherx86）注入后能生成字典文件，但不显示界面、进程直接消失。
字典文件能生成说明 DLL 加载、配置、QStringBridge/翻译初始化都成功；崩溃发生在界面创建时
第一次调用被 Hook 的 Qt 函数。

**根因**：x86 下 C++ 非静态成员函数是 `__thiscall`（`this` 走 ECX），而旧版 typedef 是
`void (*)(void* pThis, ...)` 即 `__cdecl`，把 `pThis` 当第一个**栈**参数。调用约定不匹配导致
参数整体错位、栈损坏 → 崩溃。x64 只有一种调用约定（this 走 RCX = 第一个参数），所以原项目
在 x64 上一直正常，该问题仅在 x86 暴露。`QFileDialog` 的静态函数（导出名编码 `SA`）是
`__cdecl`，不受影响。QString 的构造/析构/utf16/size 同理也需要 thiscall。

**修复**（`common/include/CallingConvention.h` + `Hook.cpp` + `QStringBridge`）：
- 被 Hook 的成员函数用**成员函数指针**描述（`void (HookTarget::*)(...)`），编译器据此生成
  thiscall 调用；
- detour 写成 `DetourHost` 的**成员函数**，其隐式 `this` 正好接收 ECX 中的目标对象；
  内部用 `(this->*Original)(...)` 调用原函数（Original 指向 Detours trampoline）；
- `L10nBitCast` 负责函数地址 ↔ 成员函数指针的等宽位转换（有 static_assert 保证）；
- QStringBridge 的四个函数同样改为成员函数指针 + 成员调用。

**部署提醒**：x86 程序必须用 `build/bin/ida/x86/` 下的代理 DLL，架构必须匹配。
已用真实 Detours 挂接 thiscall 成员函数的实验验证：detour 收到正确 `this` 和参数、
原函数经 trampoline 正确调用、返回值正确；x86/x64 Debug 均编译通过。

### 日志与崩溃排查

日志系统（`common/include/Logger.h`）用于定位崩溃与验证汉化是否生效：

- **文件落盘**：写入 DLL 同目录的 `L10nHook.log`（UTF-8）。每条日志以
  `FILE_FLAG_WRITE_THROUGH` + `FlushFileBuffers` 立即落盘，**进程崩溃也能保留最后一条**，
  据此判断崩溃在哪一步。
- **分级**：`Off < Error < Warning < Info < Debug < Trace`，只输出 `>= Level` 的日志。
- **每行格式**：`[时间戳][pid][tid][级别][阶段] 内容`。阶段标签由 `SetPhase` 设置，
  覆盖 `init → initialize → hook.config → hook.detect-qt → hook.qstring → hook.translation
  → hook.commit → running → shutdown`。
- **关键节点已埋点**：
  - 入口：进程附加、配置加载、进程白名单判定、同步/异步初始化；
  - 每个 Hook 的候选探测（级别 Trace 可见每条候选的模块加载/导出命中/跳过原因，Debug 见命中结果）；
  - 每个 detour 的进入（Trace 级，含 `this`/`text` 指针）、翻译提取与命中；
  - **SEH 保护**：每个 detour 用 `__try/__except` 包住，访问违例等异常会记录
    `code` 和异常地址后吞掉，避免把崩溃传播回 Qt。
- **排查步骤**：
  1. 把 `[Logging] Level` 改为 `Trace`、`ToFile=true`；
  2. 用 x86 代理 DLL 启动目标程序后崩溃时，打开同目录 `L10nHook.log`；
  3. 看最后几行：若停在某个 `hook.*` 阶段 → 是初始化对应步骤的问题；
     若出现 `[ERROR][SEH]` → 是某个 detour 触发访问违例，`位置=` 字段指出是哪个 Hook；
     若停在 `running` 且无异常 → 初始化成功，问题可能不在 Hook 本身。
- 旧配置 `General.DebugLog` 仍兼容（等价于日志总开关），新配置请用 `[Logging]` 节。

### 新增一个全新的 Hook 函数

若 Hooked 函数本身也新增（现有 11 个之外），代码里（`hooks/ida/Hook.cpp`）需：

1. 若是**非静态成员函数**：在 `HookTarget` / `DetourHost` 两个结构体里各加一个同签名方法
   （Original 用成员函数指针 `void (HookTarget::*)(...)`，detour 用 `DetourHost` 成员函数，
   内部 `(this->*Original)(...)`）；若是**静态函数**：用普通 `void (*)(...)` 和自由 detour 函数。
   detour 内部用 `QStringTranslation(text)` 做翻译替换。
2. 在 `MakeHookSpecs()` 的表中增加一项（成员函数 detour 用 `L10nBitCast<void*>(&DetourHost::X)`，
   静态函数用 `reinterpret_cast<void*>(HookedX)`）：

```cpp
{L"QLabel.SetText",
 reinterpret_cast<void**>(&OriginalQLabelSetText),
 L10nBitCast<void*>(&DetourHost::SetText),
 {
     Candidate(L"Qt5Widgets.dll", "?setText@QLabel@@QAEXABVQString@@@Z"),
     Candidate(L"Qt6Widgets.dll", "?setText@QLabel@QT@@QEAAXAEBVQString@2@@Z"),
 }},
```

注册、版本兼容过滤、卸载清理均由统一流程处理，不必再改 `Initialize`/`Uninitialize`。
适配新 Qt 版本还可不改代码，直接在 INI 覆盖导出候选：

```ini
[Hook.QLabel.SetText]
Enabled=true
Candidate=Qt6Widgets.dll|?setText@QLabel@QT@@QEAAXAEBVQString@2@@Z
```

关闭某个 Hook：`[Hook.QFontMetrics.Size]` 下设 `Enabled=false`。

### 查看代码变动

工作区根目录：`C:\Users\Administrator\WorkBuddy\2026-12-19-08-58-24`

```bash
git log --oneline              # 提交历史
git show HEAD                  # 最近一次改动
git diff db7d9df..HEAD         # 从原始版本到现在的全部变化
```

约束：**禁止使用修改注册表的方案**，所有配置均为同目录 INI 文件。

因为环境已经是 x86 模式，CMake 检测到的指针大小将是 4 字节，从而自动将 HOOK_TARGET_ARCH 设置为 x86。

方案 B：手动调用 vcvarsall.bat (如果在普通 CMD/PowerShell 中)

```bat
# 1. 初始化 x86 编译环境 (路径根据你的 VS 安装位置可能不同)
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat" x86

# 2. 配置和编译
mkdir build
cd build
cmake -G "Ninja" ..
cmake --build . --config Release
```
## OrionUO 主程序内部 UI 文本汉化（ClassicUO/Orion 引擎）

游戏内选项界面（如 Sound and Music）不是 Qt、也不是 SDL2 直接画字，而是 Orion 引擎
自带的 CGUI 系统。`[ExeText]` 节提供两个 Hook 点：

1. `AssignSignature` / `AssignRva`：`std::wstring::assign(const wchar_t*, size_t)`。
   选项界面从字符串表构造文本时实际走的是这里，因此这是**主要生效点**；它直接替换
   源指针/长度，不受目标 wstring 的容量限制。
2. `Signature` / `Rva`：`CGUIText::CreateTextureW`（宽字符文本 -> 纹理的汇聚点）。
   实测此 hook 从未命中过配置界面文本，且展开技能列表时会因参数非 wstring 而崩溃，
   **默认禁用**（`Rva=0` 且不配 `Signature`）。

### 地址定位：字节签名（推荐）与固定 RVA（兜底）

每个 Hook 点都可配两种定位方式，解决 exe 升级后固定地址失效的问题：

- `Signature` / `AssignSignature`：字节签名，十六进制，`??` 表示通配任意字节。
  启动时在目标模块的 `.text` 段自动搜索，命中即得到函数地址。exe 升级后只要函数体
  字节特征没变，就自动重新定位，**无需手工改 RVA**。签名命中时跳过 `SizeOfImage` /
  入口字节校验（签名本身就是更强的版本校验）。
- `Rva` / `AssignRva`：固定 RVA，签名未命中时作为兜底；此时启用 `SizeOfImage` /
  入口字节校验防错位。两者都不配则禁用该 Hook。
- `SignatureIndex` / `AssignSignatureIndex`：多处命中时取第几个（默认 0）。
- `SignatureOffset` / `AssignSignatureOffset`：命中位置到函数入口的偏移（默认 0）。

```ini
[ExeText]
Enabled=true
Module=OrionUO.exe          ; 目标模块（<main> 表示主程序）
Dictionary=Dictionaries/orion_ui.txt ; UI 专用字典（与 Qt 字典隔离）
WriteUntranslated=false     ; UI 文本量大，默认不自动写回未翻译词条
Diagnostics=false           ; 排查时改 true：把前 200 次 + 每 1000 次调用的源文本/命中写入日志

; 主要 Hook 点：wstring::assign，24 字节签名自动定位（相对跳转偏移用 ?? 通配）
AssignSignature=53 55 8B 6C 24 10 56 57 8B F9 8B 5F 14 3B EB 77 ?? 89 7C 24 18 8B C7 83 FB 08 72 ??
AssignRva=0x269C0           ; 签名失败时的兜底 RVA
AssignEntryBytes=53558B6C241056578BF98B5F14 ; 兜底模式的入口字节校验
SizeOfImage=0x27A1000       ; 兜底模式的镜像大小校验（签名命中时跳过）

; 禁用中的 Hook 点：CreateTextureW（取消 Signature 注释即可启用，但不建议）
Rva=0
EntryBytes=83EC10535556578BF9
```

**签名怎么写**：用 IDA/dumpbin 反汇编函数入口，取前 20~30 字节机器码。把会随版本变化的
字节换成 `??`——典型是**绝对地址/相对跳转偏移/虚表偏移**（如 `mov ecx, [0x02AAA57C]`
里的 `7C A5 AA 02`、`ja +0x3C` 里的 `3C`）。保留函数序言和关键指令作为指纹。选好后
务必全 `.text` 段搜索确认**唯一命中**，否则用 `SignatureIndex` 挑选，或加长签名。
日志里会打印 `签名命中 rva=0x...`，可直接核对定位结果。

**字典维护**：`Dictionaries/orion_ui.txt` 为 UTF-8（无 BOM）、tab 分隔、`原文\t译文` 格式，
已从 exe 字符串表整段提取并翻译了 **757 条** UI 文本，覆盖全部配置页（声音、Orion、
语言、聊天、宏、界面、显示、声望、杂项、配置文件）及常见游戏内面板。发现新的英文 UI
文本时，在该文件加一行即可，无需重编译。收集未翻译词条有两种方式：

1. 把 `WriteUntranslated` 改为 true 后运行一次，源文本自动追加到字典；
2. 把 `Diagnostics` 改为 true 后运行，日志里搜 `assign#... src=xxx hit=0`，把 `src=`
   后面的英文原文补成词条。排查完记得改回 false，避免日志刷屏。

注意：`Diagnostics` 只记录前 200 次和每 1000 次调用，是抽样而非全量；因此日志里看到
`hit=0` 不代表没翻译——真正命中的调用可能落在没被记录的序号上。判断生效与否以界面
实际显示为准。

**从 exe 批量提取/补全字典**：配置界面的所有文本是 `.rdata` 段里连续的 UTF-16LE
null 分隔字符串，可直接整段提取，无需逐页截图。工具链在 `tools/analysis/`：

```bash
# 1. 扫描 exe 的 0x280000~0x290000 区间，导出去重后的英文文本到 exe_ui_strings.txt
#    （逻辑见下方说明；若 exe 换版，区间可能变化，用 IDA 确认字符串表范围）
# 2. 把译文按 "原文<TAB>译文" 写入 full_dict.tsv
# 3. 校验并生成字典（原文必须与 exe 表精确匹配，含空格/标点）
python tools/analysis/build_ui_dict.py
```

`build_ui_dict.py` 会逐条校验 TSV 的原文是否精确存在于 `exe_ui_strings.txt`，
不匹配的行会打印出来（常见错误：漏了句尾句点、前后空格、BOM），修正后再生成。

**换版后怎么办**：绝大多数情况下**什么都不用做**——只要函数体字节签名没变，程序启动
时会自动在新 exe 的 `.text` 段搜到新地址，界面照常汉化。日志里确认这一行即可：

```
[ExeText] 签名命中 rva=0x新地址（匹配序号=0, offset=0x0）
```

只有签名也失配时（例如编译器重排了指令、函数实现大改），才会回退到固定 RVA + 入口
字节校验，并在日志里写 `签名未在代码段命中` / `入口字节不匹配`。此时界面保持英文但
**不会崩溃**。处理办法：用 IDA/dumpbin 打开新 exe，重新取该函数的入口机器码，按上面的
规则把易变字节换成 `??`，更新 `AssignSignature` 即可，不需要重编译 DLL。

历史教训：旧 idb 与 exe 版本可能不一致，取签名务必以**当前 exe** 的反汇编为准。

**实现原理与安全**：exe 用 VS2017 的 MSVCP140.dll，本 DLL 用 VS2026 静态 CRT，跨 CRT
传 STL 对象会崩溃。因此 detour 不构造/传递 STL 对象：`AssignWString` 命中后把源指针和
长度换成译文字节再调用原函数。全程带 SEH 保护。`CreateTextureW` 因就地改写 wstring 有
崩溃风险已禁用，见上文说明。

**签名搜索的实现**：`ResolveExeTargetAt` 先读模块 PE 头拿到 `.text` 段的 RVA/大小，
在该范围内逐字节匹配签名（支持 `??` 通配），命中后按 `SignatureIndex` 和
`SignatureOffset` 算出最终入口；签名命中直接返回，不再做 `SizeOfImage`/入口字节校验。
签名失败且有固定 RVA 时回退到旧路径（带版本校验）。代码在 `hooks/ida/Hook.cpp` 的
`ParseSignature` / `FindSignatureInModule` / `ResolveExeTargetAt`，配置结构在
`Config.h` 的 `ExeTargetLocator`——将来新增 exe 内部 Hook 点，只需在配置里加一段
`XxxSignature` + `XxxRva`，并在注册处调用 `ResolveExeTargetAt`，无需改定位逻辑。


## 字典自动翻译工具（translations.txt）

`Dictionaries/translations.txt` 是首次运行 Hook 时自动生成的大字典。该工具把其中
「原文=译文」的未翻译条目提取出来，交给 WorkBuddy 批量翻译后再合并回去，全程不重编译。

```bash
# 1. 查看完成度
python tools/translate_dict.py stats

# 2. 导出未翻译条目到 pending.tsv（自动排除路径/URL/语言代码/版本号等技术字符串）
python tools/translate_dict.py extract

# 3. 把 pending.tsv 交给 WorkBuddy 翻译。WorkBuddy 会：
#    - 排除不该翻译的内容：UO 法术/技能名（Fireball、Magery...）、用户配置数据
#      （profile 名、服务器名、物品代码）、快捷键绑定描述、按键名等；
#    - 保留 HTML 富文本标签（<html>/<p>/<span>）和颜色值，只翻译其中的文字；
#    - 保持术语一致（档案/账号/启动/服务器...）；
#    生成 done.tsv（原文<TAB>译文）。
# 4. 合并译文回字典（自动跳过译文无中文的条目，如按键名）
python tools/translate_dict.py apply D:/Orion\ Launcherx86/Dictionaries/translations.txt tools/analysis/done.tsv
```

**关键原则**：不是所有英文都该翻译。法术/技能名、物品序列号、用户 profile 名、
快捷键（`Ctrl`/`Shift`/`Enter`）、HTML 标签、路径等都是功能性数据，翻译会破坏程序。
工具提取后会再由 WorkBuddy 二次筛选，只翻真正的界面标签和说明文字。

当前状态：translations.txt 共 2071 条，已翻译 1226 条（59.2%）；剩余约 845 条均为
上述不该翻译的专有名词/数据。原文件备份为 `translations.txt.before_auto_20261220.bak`。

相关辅助脚本在 `tools/analysis/`：`trans_real.txt`（筛选后的待译清单）、
`zh_part1.txt` / `zh_part2.txt`（WorkBuddy 译文）、`build_done.py`（按行号配对生成 done.tsv）。
