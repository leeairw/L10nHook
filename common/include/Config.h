#pragma once

#include "QStringBridge.h"

#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

// 配置层：从 DLL 同目录的 INI 文件读取运行参数。
// 设计约束：仅使用文件，不访问注册表。
namespace Config {

// 一个 Hook 导出候选：模块名 + 导出符号名。
struct Candidate {
    std::wstring module;
    std::string symbol;
};

// 单个 Hook 的覆盖配置。
struct HookOptions {
    bool enabled = true;                 // 该 Hook 是否启用
    bool hasCandidateOverride = false;   // 是否用 candidates 覆盖代码内置候选
    std::vector<Candidate> candidates;
};

// QString ABI 解析候选配置，来自 [QString.x64] / [QString.x86]。
// 某项为空时对应解析使用代码内置候选表。
struct QStringResolveOptions {
    std::vector<QStringBridge::ResolveSpec> constructor;
    std::vector<QStringBridge::ResolveSpec> destructor;
    std::vector<QStringBridge::ResolveSpec> utf16;
    std::vector<QStringBridge::ResolveSpec> size;
};

// 日志配置，来自 [Logging] 节。
struct LoggingSettings {
    bool enabled = true;                 // 总开关
    int level = 3;                       // 最低级别：0=Off 1=Error 2=Warning 3=Info 4=Debug 5=Trace
    bool toFile = true;                  // 是否写文件
    bool toDebugView = true;             // 是否输出到 DebugView
    std::wstring file = L"L10nHook.log"; // 日志文件名（相对 DLL 目录；绝对路径亦可）
    std::size_t maxFileBytes = 1024u * 1024u; // 文件超过此大小后从头覆盖
};

// 全局配置。
struct Settings {
    // [General]
    bool enabled = true;                 // 总开关
    bool processFilter = true;           // 是否按进程名过滤
    std::vector<std::wstring> allowedProcesses; // 允许的进程名（不含路径）
    bool asyncInit = true;               // 是否在独立线程初始化
    bool debugLog = true;                // 是否输出调试日志（兼容旧配置；等价于 Logging.Enabled+级别 Info）

    // [Logging]
    LoggingSettings logging;

    // [Qt]
    std::wstring qtCoreModule;           // 为空=自动检测；否则如 Qt6Core.dll

    // [QString.x64] / [QString.x86]
    QStringResolveOptions qstringResolve;

    // [Translation]
    std::wstring dictionary = L"Dictionaries/translations.txt";
    bool filterChineseSourceWrites = true;
    bool writeUntranslated = true;

    // 单个 exe 内部 Hook 点的定位方式。
    // 优先用 signature 在模块代码段搜索（支持 ?? 通配符字节）；签名为空时退回固定 rva。
    // 这样 exe 升级后只要函数体字节特征没变，就能自动重新定位，无需手工改 RVA。
    struct ExeTargetLocator {
        unsigned long long rva = 0;              // 固定 RVA（签名搜索失败时的兜底）
        std::string signature;                    // 字节签名，十六进制，?? = 任意字节
        unsigned long long signatureOffset = 0;  // 命中位置相对函数入口的偏移
        int signatureIndex = 0;                  // 多处命中时取第几个（0 起）
        std::string entryBytes;                  // 可选：固定 RVA 处的入口字节校验

        ExeTargetLocator() = default;
        ExeTargetLocator(unsigned long long r, const char* bytes)
            : rva(r), entryBytes(bytes != nullptr ? bytes : "") {}
    };

    // [ExeText] 主程序内部文本渲染 Hook（ClassicUO/Orion 引擎的 CGUIText）。
    // 与 Qt 导出 Hook 分离：按字节签名/固定 RVA 定位，带 SizeOfImage 校验防错位。
    struct ExeTextHookSettings {
        bool enabled = false;                 // 默认关闭，显式开启才生效
        std::wstring module = L"OrionUO.exe"; // 目标主程序模块名
        unsigned long long sizeOfImage = 0;    // 期望的 SizeOfImage（0=不校验）
        // CGUIText::CreateTextureW（宽字符文本 -> 纹理）。
        // 实测此 hook 在展开技能列表时会收到非 wstring 对象而崩溃，默认禁用。
        ExeTargetLocator createTextureW;
        // std::wstring::assign(const wchar_t*, size_t)：选项界面字符串表统一从这里构造，
        // 是实际命中的主要翻译切入点。
        ExeTargetLocator wstringAssign{0x269C0, "53558B6C241056578BF98B5F14"};
        std::wstring dictionary = L"Dictionaries/orion_ui.txt"; // UI 专用字典
        bool writeUntranslated = false;        // UI 文本量大，默认不自动写回
        bool diagnostics = false;              // 输出每次 hook 调用的源文本/命中情况
    } exeText;

    // [Hooks] / [Hook.<Name>]
    std::unordered_map<std::wstring, HookOptions> hooks;
};

// 返回 DLL 同目录下的默认配置文件路径（<dll dir>/L10nHook.ini）。
std::wstring DefaultPath();

// 若 path 为相对路径，则拼接到 DLL 同目录；绝对路径原样返回。
std::wstring ResolvePath(const std::wstring& path);

// 从 INI 文件加载配置。文件不存在时使用内置默认值并返回 true。
bool Load(const wchar_t* path, Settings& out, std::wstring* error = nullptr);

// 按逻辑名查找 Hook 配置，名字大小写不敏感。不存在时返回 nullptr。
const HookOptions* FindHook(const Settings& settings, const wchar_t* name);

} // namespace Config
