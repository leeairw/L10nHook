# 项目长期记忆

## 项目目标
基于 `L10nHook-master`（IDA 汉化 Hook 工具）源码重构：
- 适用性更广（支持不同 IDA 版本 / 架构 / Qt 版本）
- 配置更灵活（硬编码项外置到配置）
- 新增 Qt 函数 Hook 时维护更方便（声明式 Hook 表 / 统一注册）

## 硬性约束
- **禁止使用修改注册表的方案**（用户明确要求，2026-12-19）。所有实现不得依赖注册表读写。
- **注入 DLL 必须静态链接 CRT（/MT）**：CMakeLists.txt 已全局设 `CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`。禁止改回 /MD。原因：目标进程（如 OrionLauncher.exe）自带旧版 MSVCP140.dll(14.12)，跨 CRT 版本 std::mutex/thread_local ABI 冲突会在初始化阶段 0xC0000005 崩溃（2026-12-19 已踩坑并修复）。验证标准：dumpbin /dependents 产物只应含 USER32/KERNEL32，不含 MSVCP140/VCRUNTIME140。
- **多代理 DLL 进程必须有单例守卫**：version.dll 与 winmm.dll 各编译完整 Hook+Detours，程序同时加载两者会产生两个异步初始化线程重复 DetourAttach 同一批函数，确定性 0xC0000005（崩溃可落在 VERSION.dll 自身）。dllmain.cpp 的 Initialize() 已用带 PID 的 `Local\L10nHook_InitGuard_<pid>` 命名 Mutex 保证只有一个代理安装 Hook（2026-12-19 已修复）。新增代理 DLL 时必须复用此守卫，勿移除。
- **注入目标进程内不可跨 CRT 传 STL 对象**：exe 用旧 MSVCP140.dll，DLL 用 VS2026 静态 CRT。hook exe 内部函数（如 CGUIText::CreateTextureW）时，只能「就地改写」传入的 std::wstring 字符缓冲区（按 MSVC x86 布局 [+0x10]=size/[+0x14]=capacity，capacity<8 为 SSO），译文长度必须 <= capacity，绝不构造新对象或重新分配。
- **hook exe 内部函数地址必须以当前 exe 为准**：IDA 旧 idb 与 exe 版本可能不一致，符号地址会整体偏移（曾遇 +0x2120）。用 dumpbin /DISASM 对当前 exe 反汇编确认入口，并用 SizeOfImage + 入口字节双重校验（配置 [ExeText]）。校验失败会跳过 hook 不崩溃。

## 版本管理
- 工作区已初始化 Git，原始源码基线提交：`db7d9df chore: import upstream L10nHook-master baseline`
- 后续每个独立改动单独 commit，用户通过 `git diff` / 源代码管理面板查看变动。
