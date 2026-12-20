#include "Hook.h"

#include <Windows.h>

#include "CallingConvention.h"
#include "Config.h"
#include "DetoursHook.h"
#include "Encoding.h"
#include "Logger.h"
#include "ModuleUtils.h"
#include "QStringBridge.h"
#include "TranslationManager.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <string>
#include <string_view>
#include <vector>

// ============================================================================
// 新增一个 Qt 函数 Hook 只需两步：
//   1) 定义函数指针类型 + Original 变量 + Hooked 函数（签名必须与被 Hook 函数一致）
//   2) 在 kHookSpecs 中增加一项（逻辑名 / Original / Detour / 内置候选导出名）
// 启用开关、候选导出名均可在 L10nHook.ini 中覆盖，无需重新编译：
//   [Hook.<逻辑名>]
//   Enabled=true
//   Candidate=Qt6Widgets.dll|?setText@QLabel@QT@@QEAAXAEBVQString@2@@Z
// ============================================================================

// ---------------------------------------------------------------------------
// x86 调用约定适配：Qt 的非静态成员函数是 __thiscall（this 走 ECX），
// MSVC 不允许对自由函数/自由函数指针施加 __thiscall。故：
//   * Original 用"成员函数指针"描述，编译器据此生成正确的 thiscall 调用；
//   * detour 写成 DetourHost 的成员函数，其隐式 this 正好接收 ECX 中的对象；
//   * detour 内部通过 (this->*Original)(...) 调用原函数。
// 静态函数（QFileDialog，导出名编码 SA）是 __cdecl，保持普通函数指针不变。
// 宿主类用空类（单继承），保证成员函数指针与普通指针等宽，可与 void* 互转。
struct HookTarget {
    void DrawText3(void* pointF, const void* text, int textFlags, int justificationPadding);
    void DrawText4(void* rect, int flags, const void* text, void* boundingRect);
    void DrawText5(void* rectangle, const void* text, void* option);
    void DrawText6(void* rectangle, int flags, const void* text, void* boundingRect);
    void SetText(const void* text);
    void SetItemText(const void* text);
    void SetTreeItemText(int column, const void* text);
    void SetTitle(const void* text);
    void* FontMetricsSize(void* result, int flags, void* text, int tabStops, int* tabArray);
    // OrionUO (ClassicUO 引擎) 内部文本：CGUIText::CreateTextureW/A
    // CreateTextureW(const uchar& font, const wstring& text, const wstring& text2,
    //                const int& width, const TEXT_ALIGN_TYPE& align, const ushort& cell)
    void CreateTextureW(const void* font, const void* text, const void* text2,
                        const void* width, const void* align, const void* cell);
    // CreateTextureA(const uchar& font, const string& text,
    //                const int& width, const TEXT_ALIGN_TYPE& align, const ushort& cell)
    void CreateTextureA(const void* font, const void* text, const void* width,
                        const void* align, const void* cell);
    // OrionUO 内部：std::wstring::assign(const wchar_t*, size_t)
    // 选项界面字符串表统一经此函数进入 wstring，是最可靠的翻译切入点。
    void* AssignWString(const void* source, std::size_t length);
};

using QPainterDrawText3_t = void (HookTarget::*)(void*, const void*, int, int);
using QPainterDrawText4_t = void (HookTarget::*)(void*, int, const void*, void*);
using QPainterDrawText5_t = void (HookTarget::*)(void*, const void*, void*);
using QPainterDrawText6_t = void (HookTarget::*)(void*, int, const void*, void*);
using QLabelSetText_t = void (HookTarget::*)(const void*);
using QListWidgetItemSetText_t = void (HookTarget::*)(const void*);
// QTreeWidgetItem::setText(int column, const QString&) 比列表项多一个列号参数，
// detour 与 Original 都必须带上该 int，否则 x86 thiscall 栈布局错位会崩溃。
using QTreeWidgetItemSetText_t = void (HookTarget::*)(int, const void*);
using QWindowSetTitle_t = void (HookTarget::*)(const void*);
using QFontMetricsSize_t = void* (HookTarget::*)(void*, int, void*, int, int*);
// OrionUO 内部文本：thiscall 成员函数，参数均为引用（x86 上即指针）。
using CreateTextureW_t = void (HookTarget::*)(const void*, const void*, const void*, const void*, const void*, const void*);
using CreateTextureA_t = void (HookTarget::*)(const void*, const void*, const void*, const void*, const void*);
using WStringAssign_t = void* (HookTarget::*)(const void*, std::size_t);

// 成员函数指针必须能与 void* 等宽互转（Detours 通过 void** 传递地址）。
static_assert(sizeof(QPainterDrawText3_t) == sizeof(void*),
              "member function pointer size mismatch with void*");

QPainterDrawText3_t OriginalDrawText3 = nullptr;
QPainterDrawText4_t OriginalDrawText4 = nullptr;
QPainterDrawText5_t OriginalDrawText5 = nullptr;
QPainterDrawText6_t OriginalDrawText6 = nullptr;
QLabelSetText_t OriginalQLabelSetText = nullptr;
QListWidgetItemSetText_t OriginalQListWidgetItemSetText = nullptr;
QTreeWidgetItemSetText_t OriginalQTreeWidgetItemSetText = nullptr;
QWindowSetTitle_t OriginalQWindowSetTitle = nullptr;
QFontMetricsSize_t OriginalQFontMetricsSize = nullptr;
CreateTextureW_t OriginalCreateTextureW = nullptr;
CreateTextureA_t OriginalCreateTextureA = nullptr;
WStringAssign_t OriginalWStringAssign = nullptr;

// detour 宿主：每个方法的 this 即被 Hook 的 Qt 对象指针。
struct DetourHost {
    void DrawText3(void* pointF, const void* text, int textFlags, int justificationPadding);
    void DrawText4(void* rect, int flags, const void* text, void* boundingRect);
    void DrawText5(void* rectangle, const void* text, void* option);
    void DrawText6(void* rectangle, int flags, const void* text, void* boundingRect);
    void SetText(const void* text);
    void SetItemText(const void* text);
    void SetTreeItemText(int column, const void* text);
    void SetTitle(const void* text);
    void* FontMetricsSize(void* result, int flags, void* text, int tabStops, int* tabArray);
    void CreateTextureW(const void* font, const void* text, const void* text2,
                        const void* width, const void* align, const void* cell);
    void CreateTextureA(const void* font, const void* text, const void* width,
                        const void* align, const void* cell);
    void* AssignWString(const void* source, std::size_t length);
};

// QFileDialog 静态函数：__cdecl，保持普通函数指针。
using QFileDialogGetOpenFileName_t = void* (*)(void* outQString, void* parent, const void* caption, const void* dir, const void* filter, void* selectedFilter, unsigned int options);
QFileDialogGetOpenFileName_t OriginalQFileDialogGetOpenFileName = nullptr;
void* HookedQFileDialogGetOpenFileName(void* outQString, void* parent, const void* caption, const void* dir, const void* filter, void* selectedFilter, unsigned int options);

using QFileDialogGetExistingDirectory_t = void* (*)(void* outQString, void* parent, const void* caption, const void* dir, unsigned int options);
QFileDialogGetExistingDirectory_t OriginalQFileDialogGetExistingDirectory = nullptr;
void* HookedQFileDialogGetExistingDirectory(void* outQString, void* parent, const void* caption, const void* dir, unsigned int options);

static DetoursHook detoursHook_;
static QStringBridge qstringBridge_;
static Config::Settings settings_;
static std::wstring qtSeries_;
static bool g_writeUntranslated = true;
static bool g_exeTextWriteUntranslated = false;
static bool g_exeTextDiagnostics = false;
static volatile long g_exeTextCallCount = 0;
static volatile long g_wstringAssignCallCount = 0;

static QStringBridge::ScopedQString QStringTranslation(const void* text, bool allowUntranslatedWrite = true);

// ---------------------------------------------------------------------------
// SEH 保护：detour 运行在目标程序线程上，任何访问违例都会让进程直接消失。
// 用 __try/__except 包住 detour 主体，异常时写日志；__try 隔离在独立模板函数里，
// 避免与 lambda 内的 C++ 对象展开冲突（MSVC C2712）。
// ---------------------------------------------------------------------------
static LONG CaptureSeh(const char* tag, unsigned long code, EXCEPTION_POINTERS* info) {
    const void* address = (info != nullptr && info->ExceptionRecord != nullptr)
                              ? info->ExceptionRecord->ExceptionAddress
                              : nullptr;
    Logger::LogException(tag, code, address);
    return EXCEPTION_EXECUTE_HANDLER;
}

template <typename Fn>
static void SehGuard(const char* tag, Fn&& fn) {
    __try {
        fn();
    }
    __except (CaptureSeh(tag, GetExceptionCode(), GetExceptionInformation())) {
        // 异常已被记录；吞掉异常，避免把崩溃传播回 Qt。
    }
}

// ============================================================================
// OrionUO 主程序内部文本 Hook（ClassicUO/Orion 引擎）
// ----------------------------------------------------------------------------
// 目标：CGUIText::CreateTextureW(const uchar&, const wstring&, const wstring&,
//                                const int&, const TEXT_ALIGN&, const ushort&)
// 该函数是所有 UI 宽字符文本 -> 纹理的汇聚点，选项界面文本经此渲染。
//
// 安全要点：
//  1) exe 内部函数不在导出表，用「模块基址 + RVA」定位，并校验 SizeOfImage
//     与入口字节，防止目标换版后 hook 错位；
//  2) exe 用 VS2017 MSVCP140.dll，本 DLL 用 VS2026 静态 CRT，绝不能跨 CRT
//     传 STL 对象。detour 只「就地改写」传入 wstring 的字符缓冲区，不构造
//     新对象、不重新分配，从根源规避 CRT ABI 冲突；
//  3) 译文长度必须 <= 原 capacity，否则放弃翻译。
// ============================================================================

namespace {

// MSVC x86 std::basic_string<wchar_t> 的布局偏移（经典 24 字节对象）。
// 反汇编实证：exe 内 `[ebx+0x10]` 为 size，`[ebx+0x14]` 为 capacity，
// capacity < 8 时字符数据内联在对象起始的 16 字节 SSO 缓冲里。
constexpr std::size_t kWStringCapacityOffset = 0x14;
constexpr std::size_t kWStringSizeOffset = 0x10;
constexpr std::size_t kWStringSsoThreshold = 8; // wchar_t 的 SSO 容量阈值

struct WStringView {
    wchar_t* data = nullptr;
    std::size_t size = 0;
    std::size_t capacity = 0;
};

// 从 exe 的 std::wstring 对象里安全提取 (data, size, capacity)。
// 不做任何内存分配，不调用任何 CRT 函数。
static bool DescribeWString(const void* object, WStringView& out) {
    if (object == nullptr) {
        return false;
    }
    const auto* bytes = static_cast<const unsigned char*>(object);
    std::size_t size;
    std::size_t capacity;
    std::memcpy(&size, bytes + kWStringSizeOffset, sizeof(size));
    std::memcpy(&capacity, bytes + kWStringCapacityOffset, sizeof(capacity));

    // 合理性校验：UI 文本不会超过 4096 字符，size 不应大于 capacity。
    if (size > 4096 || size > capacity) {
        return false;
    }

    wchar_t* data;
    if (capacity >= kWStringSsoThreshold) {
        std::memcpy(&data, bytes, sizeof(data)); // 堆指针
        if (data == nullptr) {
            return false;
        }
    } else {
        data = reinterpret_cast<wchar_t*>(const_cast<unsigned char*>(bytes)); // SSO 内联缓冲
    }

    out.data = data;
    out.size = size;
    out.capacity = capacity;
    return true;
}

// 就地改写 wstring：把译文写入原缓冲区。成功返回 true。
// 只有当译文字符数 <= capacity 时才改写，绝不重新分配内存。
static bool OverwriteWStringInPlace(const void* object, WStringView& view,
                                    std::wstring_view translated) {
    if (translated.empty() || translated.size() > view.capacity) {
        return false;
    }

    // 写入译文字符。
    for (std::size_t i = 0; i < translated.size(); ++i) {
        view.data[i] = translated[i];
    }
    // 写入 null 终止符（capacity 至少比 size 多 1，MSVC 保证）。
    view.data[translated.size()] = L'\0';

    // 更新 size 字段（容量不变，绝对安全）。
    const unsigned long long newSize = translated.size();
    std::memcpy(const_cast<unsigned char*>(static_cast<const unsigned char*>(object)) +
                    kWStringSizeOffset,
                &newSize, sizeof(std::size_t));
    view.size = translated.size();
    return true;
}

// 解析十六进制字节串 "83EC1053555657" -> 字节数组。
static bool ParseHexBytes(const std::string& hex, std::vector<unsigned char>& out) {
    out.clear();
    if (hex.size() % 2 != 0) {
        return false;
    }
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (std::size_t i = 0; i < hex.size(); i += 2) {
        const int hi = nibble(hex[i]);
        const int lo = nibble(hex[i + 1]);
        if (hi < 0 || lo < 0) {
            out.clear();
            return false;
        }
        out.push_back(static_cast<unsigned char>((hi << 4) | lo));
    }
    return !out.empty();
}

// 读取模块 PE 头里的 SizeOfImage。
static unsigned long long GetModuleSizeOfImage(HMODULE module) {
    if (module == nullptr) {
        return 0;
    }
    const auto* base = reinterpret_cast<const unsigned char*>(module);
    DWORD peOffset = 0;
    std::memcpy(&peOffset, base + 0x3C, sizeof(peOffset));
    if (peOffset == 0 || peOffset + 0x40 > 0x100000) {
        return 0;
    }
    // IMAGE_OPTIONAL_HEADER.SizeOfImage 位于 PE 头 +24(Signature4 + FileHeader20) + 56。
    DWORD sizeOfImage = 0;
    std::memcpy(&sizeOfImage, base + peOffset + 4 + 20 + 56, sizeof(sizeOfImage));
    return sizeOfImage;
}

// 字节签名：bytes 为待比较字节，mask[i]==0xFF 表示该字节必须精确匹配，0 表示通配。
struct BytePattern {
    std::vector<unsigned char> bytes;
    std::vector<unsigned char> mask;
};

// 解析 "53 55 8B ?? 57" 形式的签名；?? 表示任意字节，空白/下划线/连字符可分隔。
static bool ParseSignature(const std::string& hex, BytePattern& out) {
    out.bytes.clear();
    out.mask.clear();
    std::vector<unsigned char> nibbles;
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (const char c : hex) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '_' || c == '-') {
            continue;
        }
        if (c == '?') {
            nibbles.push_back(0xFF); // 通配标记（合法 nibble 只会是 0..15）
            continue;
        }
        const int n = nibble(c);
        if (n < 0) {
            return false;
        }
        nibbles.push_back(static_cast<unsigned char>(n));
    }
    if (nibbles.size() < 2 || nibbles.size() % 2 != 0) {
        return false;
    }
    for (std::size_t i = 0; i < nibbles.size(); i += 2) {
        const unsigned char hi = nibbles[i];
        const unsigned char lo = nibbles[i + 1];
        if ((hi == 0xFF) != (lo == 0xFF)) {
            return false; // 不支持半字节通配（如 ?5）
        }
        if (hi == 0xFF) {
            out.bytes.push_back(0);
            out.mask.push_back(0);
        } else {
            out.bytes.push_back(static_cast<unsigned char>((hi << 4) | lo));
            out.mask.push_back(0xFF);
        }
    }
    return true;
}

static bool MatchPattern(const unsigned char* p, const BytePattern& pat) {
    for (std::size_t i = 0; i < pat.bytes.size(); ++i) {
        if (pat.mask[i] != 0 && p[i] != pat.bytes[i]) {
            return false;
        }
    }
    return true;
}

// 读取模块 PE 头中 .text 段的 RVA 与大小，作为签名搜索范围。
static bool GetCodeSection(HMODULE module, unsigned long long& outRva,
                           unsigned long long& outSize) {
    const auto* base = reinterpret_cast<const unsigned char*>(module);
    DWORD peOffset = 0;
    std::memcpy(&peOffset, base + 0x3C, sizeof(peOffset));
    if (peOffset == 0 || peOffset + 0x40 > 0x100000) {
        return false;
    }
    WORD sectionCount = 0;
    WORD optionalSize = 0;
    std::memcpy(&sectionCount, base + peOffset + 6, sizeof(sectionCount));
    std::memcpy(&optionalSize, base + peOffset + 20, sizeof(optionalSize));
    const unsigned char* section = base + peOffset + 24 + optionalSize;
    for (WORD i = 0; i < sectionCount; ++i, section += 40) {
        char name[9] = {};
        std::memcpy(name, section, 8);
        if (std::strcmp(name, ".text") == 0) {
            DWORD virtualSize = 0;
            DWORD virtualAddress = 0;
            std::memcpy(&virtualSize, section + 8, sizeof(virtualSize));
            std::memcpy(&virtualAddress, section + 12, sizeof(virtualAddress));
            outRva = virtualAddress;
            outSize = virtualSize;
            return true;
        }
    }
    return false;
}

// 在模块代码段搜索字节签名，返回命中地址（已含 signatureOffset）。
static void* FindSignatureInModule(HMODULE module,
                                   const Config::Settings::ExeTargetLocator& loc,
                                   std::wstring& outError) {
    BytePattern pat;
    if (!ParseSignature(loc.signature, pat)) {
        outError = L"字节签名格式无效";
        return nullptr;
    }
    unsigned long long codeRva = 0;
    unsigned long long codeSize = 0;
    if (!GetCodeSection(module, codeRva, codeSize)) {
        outError = L"无法读取模块 .text 段";
        return nullptr;
    }
    if (codeSize <= pat.bytes.size()) {
        outError = L"代码段比签名还短";
        return nullptr;
    }

    const auto* base = reinterpret_cast<const unsigned char*>(module);
    const unsigned char* start = base + codeRva;
    const std::size_t limit = static_cast<std::size_t>(codeSize) - pat.bytes.size();
    unsigned long long matchCount = 0;
    for (std::size_t i = 0; i <= limit; ++i) {
        const unsigned char* p = start + i;
        // 快速过滤首字节（通配时不生效）
        if (pat.mask[0] != 0 && p[0] != pat.bytes[0]) {
            continue;
        }
        if (!MatchPattern(p, pat)) {
            continue;
        }
        if (matchCount++ < static_cast<unsigned long long>(loc.signatureIndex)) {
            continue;
        }
        const unsigned long long hitRva = codeRva + i + loc.signatureOffset;
        Logger::Write(Logger::Level::Info,
                      L"[ExeText] 签名命中 rva=0x%llx（匹配序号=%llu, offset=0x%llx）",
                      hitRva, matchCount - 1, loc.signatureOffset);
        return const_cast<unsigned char*>(base + hitRva);
    }
    outError = L"签名未在代码段命中（匹配数=" + std::to_wstring(matchCount) +
               L" 需要序号=" + std::to_wstring(loc.signatureIndex) + L"）";
    return nullptr;
}

// 定位器是否启用：配置了固定 RVA 或签名任意一个即可。
static bool IsLocatorEnabled(const Config::Settings::ExeTargetLocator& loc) {
    return loc.rva != 0 || !loc.signature.empty();
}

// 按配置定位 exe 内部函数地址。
// 优先签名搜索（命中时跳过 SizeOfImage/入口字节校验，因为签名本身就是版本校验）；
// 搜索失败则回退固定 RVA 并做 SizeOfImage/入口字节校验。
static void* ResolveExeTargetAt(const Config::Settings::ExeTextHookSettings& cfg,
                                const Config::Settings::ExeTargetLocator& loc,
                                std::wstring& outError) {
    if (cfg.module.empty() || !IsLocatorEnabled(loc)) {
        outError = L"Module 为空或定位器未配置（Rva=0 且无 Signature）";
        return nullptr;
    }

    // 主程序 exe 用 GetModuleHandle(nullptr)；其它模块按名字获取（须已加载）。
    HMODULE module = nullptr;
    if (_wcsicmp(cfg.module.c_str(), L"<main>") == 0) {
        module = GetModuleHandleW(nullptr);
    } else {
        module = GetModuleHandleW(cfg.module.c_str());
        if (module == nullptr) {
            module = ModuleUtils::LoadLibraryFromProcessDirectory(cfg.module.c_str());
        }
    }
    if (module == nullptr) {
        outError = L"模块未加载: " + cfg.module;
        return nullptr;
    }

    unsigned long long rva = 0;
    bool bySignature = false;
    if (!loc.signature.empty()) {
        void* sigAddress = FindSignatureInModule(module, loc, outError);
        if (sigAddress != nullptr) {
            rva = static_cast<const unsigned char*>(sigAddress) -
                  reinterpret_cast<const unsigned char*>(module);
            bySignature = true;
        } else {
            // 签名失配：有固定 RVA 则回退，走下面的版本校验；否则彻底失败。
            if (loc.rva == 0) {
                return nullptr;
            }
            Logger::Write(Logger::Level::Warning,
                          L"[ExeText] 签名定位失败，回退固定 RVA=0x%llx。reason=%s",
                          loc.rva, outError.c_str());
            rva = loc.rva;
        }
    } else {
        rva = loc.rva;
    }

    if (rva == 0) {
        outError = L"未能确定 RVA";
        return nullptr;
    }

    // 固定 RVA 模式才做镜像大小/入口字节校验；签名命中本身就是更强的版本校验。
    if (!bySignature) {
        const unsigned long long actualSize = GetModuleSizeOfImage(module);
        if (cfg.sizeOfImage != 0 && actualSize != cfg.sizeOfImage) {
            outError = L"SizeOfImage 不匹配: 期望=" + std::to_wstring(cfg.sizeOfImage) +
                       L" 实际=" + std::to_wstring(actualSize);
            return nullptr;
        }
        auto* address = reinterpret_cast<unsigned char*>(module) + static_cast<std::size_t>(rva);
        if (!loc.entryBytes.empty()) {
            std::vector<unsigned char> expected;
            if (!ParseHexBytes(loc.entryBytes, expected)) {
                outError = L"入口字节配置无效";
                return nullptr;
            }
            if (std::memcmp(address, expected.data(), expected.size()) != 0) {
                outError = L"入口字节不匹配（目标版本可能已变化）";
                return nullptr;
            }
        }
    }

    outError = L"";
    return reinterpret_cast<unsigned char*>(module) + static_cast<std::size_t>(rva);
}

static void* ResolveExeTextTarget(const Config::Settings::ExeTextHookSettings& cfg,
                                  std::wstring& outError) {
    return ResolveExeTargetAt(cfg, cfg.createTextureW, outError);
}

} // namespace

// 从 QtCore 模块名提取主版本数字，例如 Qt6Core.dll -> L"6"。
static std::wstring ExtractQtSeries(const std::wstring& moduleName) {
    const size_t pos = moduleName.find(L"Qt");
    if (pos == std::wstring::npos) {
        return {};
    }
    size_t end = pos + 2;
    while (end < moduleName.size() && moduleName[end] >= L'0' && moduleName[end] <= L'9') {
        ++end;
    }
    if (end == pos + 2) {
        return {};
    }
    return moduleName.substr(pos + 2, end - pos - 2);
}

// 候选模块筛选：
//   * 标准 Qt 模块（名字含 Qt5/Qt6）必须与当前检测到的主版本一致；
//   * 改名/自定义的库（不含 Qt 主版本标记）一律放行，交给 GetProcAddress 实际探测。
static bool IsCompatibleQtModule(const std::wstring& moduleName) {
    if (moduleName.empty()) {
        return false;
    }
    const bool hasQt5 = moduleName.find(L"Qt5") != std::wstring::npos;
    const bool hasQt6 = moduleName.find(L"Qt6") != std::wstring::npos;
    if (!hasQt5 && !hasQt6) {
        return true; // 自定义模块名：允许探测
    }
    if (qtSeries_.empty()) {
        return false;
    }
    return moduleName.find(L"Qt" + qtSeries_) != std::wstring::npos;
}

static std::wstring DetectQtCoreModuleName() {
    if (!settings_.qtCoreModule.empty()) {
        if (ModuleUtils::LoadLibraryFromProcessDirectory(settings_.qtCoreModule.c_str()) != nullptr) {
            return settings_.qtCoreModule;
        }
        Logger::Write(L"[Hook] 配置指定的 QtCore 模块不可用。module=%s", settings_.qtCoreModule.c_str());
        return {};
    }

    const wchar_t* candidates[] = {L"Qt6Core.dll", L"Qt5Core.dll"};
    for (const wchar_t* candidate : candidates) {
        if (ModuleUtils::LoadLibraryFromProcessDirectory(candidate) != nullptr) {
            return candidate;
        }
    }
    return {};
}

struct HookSpec {
    const wchar_t* name;
    void** original;
    void* detour;
    std::vector<Config::Candidate> builtinCandidates;
};

static Config::Candidate Candidate(const wchar_t* module, const char* symbol) {
    return Config::Candidate{module, symbol};
}

// 声明式 Hook 表：新增 Hook 只需在此追加一项。
static std::vector<HookSpec> MakeHookSpecs() {
    return {
        {L"QPainter.DrawText3", reinterpret_cast<void**>(&OriginalDrawText3), L10nBitCast<void*>(&DetourHost::DrawText3), {
            Candidate(L"Qt5Gui.dll", "?drawText@QPainter@QT@@QEAAXAEBVQPointF@2@AEBVQString@2@HH@Z"),
            Candidate(L"Qt6Gui.dll", "?drawText@QPainter@QT@@QEAAXAEBVQPointF@2@AEBVQString@2@HH@Z"),
            Candidate(L"Qt5Gui.dll", "?drawText@QPainter@@QEAAXAEBVQPointF@@AEBVQString@@HH@Z"),
            Candidate(L"Qt6Gui.dll", "?drawText@QPainter@@QEAAXAEBVQPointF@@AEBVQString@@HH@Z"),
        }},
        {L"QPainter.DrawText4", reinterpret_cast<void**>(&OriginalDrawText4), L10nBitCast<void*>(&DetourHost::DrawText4), {
            Candidate(L"Qt5Gui.dll", "?drawText@QPainter@QT@@QEAAXAEBVQRect@2@HAEBVQString@2@PEAV32@@Z"),
            Candidate(L"Qt6Gui.dll", "?drawText@QPainter@QT@@QEAAXAEBVQRect@2@HAEBVQString@2@PEAV32@@Z"),
            Candidate(L"Qt5Gui.dll", "?drawText@QPainter@@QEAAXAEBVQRect@@HAEBVQString@@PEAV2@@Z"),
            Candidate(L"Qt6Gui.dll", "?drawText@QPainter@@QEAAXAEBVQRect@@HAEBVQString@@PEAV2@@Z"),
        }},
        {L"QPainter.DrawText5", reinterpret_cast<void**>(&OriginalDrawText5), L10nBitCast<void*>(&DetourHost::DrawText5), {
            Candidate(L"Qt5Gui.dll", "?drawText@QPainter@QT@@QEAAXAEBVQRectF@2@AEBVQString@2@AEBVQTextOption@2@@Z"),
            Candidate(L"Qt6Gui.dll", "?drawText@QPainter@QT@@QEAAXAEBVQRectF@2@AEBVQString@2@AEBVQTextOption@2@@Z"),
            Candidate(L"Qt5Gui.dll", "?drawText@QPainter@@QEAAXAEBVQRectF@@AEBVQString@@AEBVQTextOption@@@Z"),
            Candidate(L"Qt6Gui.dll", "?drawText@QPainter@@QEAAXAEBVQRectF@@AEBVQString@@AEBVQTextOption@@@Z"),
        }},
        {L"QPainter.DrawText6", reinterpret_cast<void**>(&OriginalDrawText6), L10nBitCast<void*>(&DetourHost::DrawText6), {
            Candidate(L"Qt5Gui.dll", "?drawText@QPainter@QT@@QEAAXAEBVQRectF@2@HAEBVQString@2@PEAV32@@Z"),
            Candidate(L"Qt6Gui.dll", "?drawText@QPainter@QT@@QEAAXAEBVQRectF@2@HAEBVQString@2@PEAV32@@Z"),
            Candidate(L"Qt5Gui.dll", "?drawText@QPainter@@QEAAXAEBVQRectF@@HAEBVQString@@PEAV2@@Z"),
            Candidate(L"Qt6Gui.dll", "?drawText@QPainter@@QEAAXAEBVQRectF@@HAEBVQString@@PEAV2@@Z"),
        }},
        {L"QLabel.SetText", reinterpret_cast<void**>(&OriginalQLabelSetText), L10nBitCast<void*>(&DetourHost::SetText), {
            Candidate(L"Qt5Widgets.dll", "?setText@QLabel@QT@@QEAAXAEBVQString@2@@Z"),
            Candidate(L"Qt6Widgets.dll", "?setText@QLabel@QT@@QEAAXAEBVQString@2@@Z"),
            Candidate(L"Qt5Widgets.dll", "?setText@QLabel@@QEAAXAEBVQString@@@Z"),
            Candidate(L"Qt6Widgets.dll", "?setText@QLabel@@QEAAXAEBVQString@@@Z"),
        }},
        {L"QListWidgetItem.SetText", reinterpret_cast<void**>(&OriginalQListWidgetItemSetText), L10nBitCast<void*>(&DetourHost::SetItemText), {
            Candidate(L"Qt5Widgets.dll", "?setText@QListWidgetItem@@QAEXABVQString@@@Z"),
            Candidate(L"Qt5Widgets.dll", "?setText@QListWidgetItem@QT@@QEAAXAEBVQString@2@@Z"),
            Candidate(L"Qt6Widgets.dll", "?setText@QListWidgetItem@QT@@QEAAXAEBVQString@2@@Z"),
            Candidate(L"Qt5Widgets.dll", "?setText@QListWidgetItem@@QEAAXAEBVQString@@@Z"),
            Candidate(L"Qt6Widgets.dll", "?setText@QListWidgetItem@@QEAAXAEBVQString@@@Z"),
        }},
        {L"QTreeWidgetItem.SetText", reinterpret_cast<void**>(&OriginalQTreeWidgetItemSetText), L10nBitCast<void*>(&DetourHost::SetTreeItemText), {
            Candidate(L"Qt5Widgets.dll", "?setText@QTreeWidgetItem@@QAEXHABVQString@@@Z"),
            Candidate(L"Qt5Widgets.dll", "?setText@QTreeWidgetItem@QT@@QEAAXHAEBVQString@2@@Z"),
            Candidate(L"Qt6Widgets.dll", "?setText@QTreeWidgetItem@QT@@QEAAXHAEBVQString@2@@Z"),
            Candidate(L"Qt5Widgets.dll", "?setText@QTreeWidgetItem@@QEAAXHAEBVQString@@@Z"),
            Candidate(L"Qt6Widgets.dll", "?setText@QTreeWidgetItem@@QEAAXHAEBVQString@@@Z"),
        }},
        {L"QWindow.SetTitle", reinterpret_cast<void**>(&OriginalQWindowSetTitle), L10nBitCast<void*>(&DetourHost::SetTitle), {
            Candidate(L"Qt5Gui.dll", "?setTitle@QWindow@QT@@QEAAXAEBVQString@2@@Z"),
            Candidate(L"Qt6Gui.dll", "?setTitle@QWindow@QT@@QEAAXAEBVQString@2@@Z"),
            Candidate(L"Qt5Gui.dll", "?setTitle@QWindow@@QEAAXAEBVQString@@@Z"),
            Candidate(L"Qt6Gui.dll", "?setTitle@QWindow@@QEAAXAEBVQString@@@Z"),
        }},
        {L"QFileDialog.GetOpenFileName", reinterpret_cast<void**>(&OriginalQFileDialogGetOpenFileName), reinterpret_cast<void*>(HookedQFileDialogGetOpenFileName), {
            Candidate(L"Qt5Widgets.dll", "?getOpenFileName@QFileDialog@QT@@SA?AVQString@2@PEAVQWidget@2@AEBV32@11PEAV32@V?$QFlags@W4Option@QFileDialog@QT@@@2@@Z"),
            Candidate(L"Qt6Widgets.dll", "?getOpenFileName@QFileDialog@QT@@SA?AVQString@2@PEAVQWidget@2@AEBV32@11PEAV32@V?$QFlags@W4Option@QFileDialog@QT@@@2@@Z"),
        }},
        {L"QFileDialog.GetExistingDirectory", reinterpret_cast<void**>(&OriginalQFileDialogGetExistingDirectory), reinterpret_cast<void*>(HookedQFileDialogGetExistingDirectory), {
            Candidate(L"Qt5Widgets.dll", "?getExistingDirectory@QFileDialog@QT@@SA?AVQString@2@PEAVQWidget@2@AEBV32@1V?$QFlags@W4Option@QFileDialog@QT@@@2@@Z"),
            Candidate(L"Qt6Widgets.dll", "?getExistingDirectory@QFileDialog@QT@@SA?AVQString@2@PEAVQWidget@2@AEBV32@1V?$QFlags@W4Option@QFileDialog@QT@@@2@@Z"),
        }},
        {L"QFontMetrics.Size", reinterpret_cast<void**>(&OriginalQFontMetricsSize), L10nBitCast<void*>(&DetourHost::FontMetricsSize), {
            Candidate(L"Qt5Gui.dll", "?size@QFontMetrics@@QEBA?AVQSize@@HAEBVQString@@HPEAH@Z"),
            Candidate(L"Qt6Gui.dll", "?size@QFontMetrics@@QEBA?AVQSize@@HAEBVQString@@HPEAH@Z"),
            Candidate(L"Qt6Gui.dll", "?size@QFontMetrics@QT@@QEBA?AVQSize@2@HAEBVQString@2@HPEAH@Z"),
            Candidate(L"Qt5Gui.dll", "?size@QFontMetrics@QT@@QEBA?AVQSize@2@HAEBVQString@2@HPEAH@Z"),
        }},
    };
}

static void ResetAllOriginals(const std::vector<HookSpec>& specs) {
    for (const HookSpec& spec : specs) {
        if (spec.original != nullptr) {
            *spec.original = nullptr;
        }
    }
}

// 通用注册流程：候选来源可为配置覆盖或内置表，兼容性过滤与日志统一处理。
static bool RegisterHookFunction(const HookSpec& spec) {
    if (spec.original == nullptr || spec.detour == nullptr) {
        Logger::Write(L"[Hook] Hook 规格参数无效。name=%s", spec.name);
        return false;
    }

    *spec.original = nullptr;

    const Config::HookOptions* options = Config::FindHook(settings_, spec.name);
    if (options != nullptr && !options->enabled) {
        Logger::Write(Logger::Level::Info, L"[Hook] Hook 已被配置禁用。name=%s", spec.name);
        return true;
    }

    const bool useConfig =
        (options != nullptr && options->hasCandidateOverride);
    const std::vector<Config::Candidate>& candidates =
        useConfig ? options->candidates : spec.builtinCandidates;

    Logger::Write(Logger::Level::Debug,
                  L"[Hook] 开始探测候选。name=%s 来源=%s 候选数=%zu",
                  spec.name, useConfig ? L"配置" : L"内置", candidates.size());

    for (const Config::Candidate& candidate : candidates) {
        const wchar_t* symbolWide = U82W(candidate.symbol.c_str());
        if (!IsCompatibleQtModule(candidate.module)) {
            Logger::Write(Logger::Level::Trace,
                          L"[Hook] 候选因 Qt 主版本不匹配跳过。module=%s symbol=%s",
                          candidate.module.c_str(), symbolWide);
            continue;
        }

        HMODULE module = ModuleUtils::LoadLibraryFromProcessDirectory(candidate.module.c_str());
        if (module == nullptr) {
            Logger::Write(Logger::Level::Trace,
                          L"[Hook] 模块加载失败。module=%s symbol=%s",
                          candidate.module.c_str(), symbolWide);
            continue;
        }

        void* address = reinterpret_cast<void*>(GetProcAddress(module, candidate.symbol.c_str()));
        if (address == nullptr) {
            Logger::Write(Logger::Level::Trace,
                          L"[Hook] 导出不存在。module=%s symbol=%s",
                          candidate.module.c_str(), symbolWide);
            continue;
        }

        Logger::Write(Logger::Level::Debug,
                      L"[Hook] 候选命中。name=%s module=%s symbol=%s address=%p",
                      spec.name, candidate.module.c_str(), symbolWide, address);

        *spec.original = address;
        if (!detoursHook_.Register(spec.original, spec.detour)) {
            Logger::Write(L"[Hook] 注册 Hook 失败。name=%s module=%s symbol=%s address=%p",
                          spec.name, candidate.module.c_str(), U82W(candidate.symbol.c_str()), address);
            *spec.original = nullptr;
            return false;
        }

        Logger::Write(L"[Hook] 注册 Hook 成功。name=%s module=%s symbol=%s address=%p",
                      spec.name, candidate.module.c_str(), U82W(candidate.symbol.c_str()), address);
        return true;
    }

    // 某个 Hook 找不到符号不视为致命错误，保持原项目“尽力 Hook”的行为。
    Logger::Write(L"[Hook] 未找到可用导出，跳过该 Hook。name=%s", spec.name);
    return true;
}

bool Hook::Initialize() {
    Logger::SetPhase("hook.config");
    const std::wstring configPath = Config::DefaultPath();
    std::wstring configError;
    if (!Config::Load(configPath.c_str(), settings_, &configError)) {
        Logger::Write(Logger::Level::Error, L"[Hook] 加载配置失败。path=%s error=%s",
                      configPath.c_str(), configError.c_str());
        return false;
    }
    Logger::Write(Logger::Level::Info, L"[Hook] 已加载配置。path=%s enabled=%d",
                  configPath.c_str(), settings_.enabled ? 1 : 0);

    if (!settings_.enabled) {
        Logger::Write(Logger::Level::Info, L"[Hook] 配置中已禁用全部 Hook。");
        return false;
    }

    Logger::SetPhase("hook.detect-qt");
    const std::vector<HookSpec> specs = MakeHookSpecs();
    Logger::Write(Logger::Level::Info, L"[Hook] Hook 规格数=%zu", specs.size());

    const std::wstring qtCoreModuleName = DetectQtCoreModuleName();
    if (qtCoreModuleName.empty()) {
        Logger::Write(Logger::Level::Error, L"[Hook] 未找到可用的 QtCore 模块（可在配置中指定 Qt.CoreModule）。");
        return false;
    }
    qtSeries_ = ExtractQtSeries(qtCoreModuleName);
    Logger::Write(Logger::Level::Info, L"[Hook] 已选择 QtCore 模块。module=%s series=%s",
                  qtCoreModuleName.c_str(), qtSeries_.c_str());

    // 逐个 Hook 探测候选并注册。每个阶段单独打点，便于定位崩溃位置。
    for (const HookSpec& spec : specs) {
        Logger::Write(Logger::Level::Info, L"[Hook] --- 注册 %s ---", spec.name);
        RegisterHookFunction(spec);
    }
    Logger::Write(Logger::Level::Info, L"[Hook] 全部 Hook 候选探测结束。");

    Logger::SetPhase("hook.qstring");
    QStringBridge::Config qstringBridgeConfig;
    qstringBridgeConfig.module_name = qtCoreModuleName;
    qstringBridgeConfig.load_if_missing = false;
    qstringBridgeConfig.constructorCandidates = settings_.qstringResolve.constructor;
    qstringBridgeConfig.destructorCandidates = settings_.qstringResolve.destructor;
    qstringBridgeConfig.utf16Candidates = settings_.qstringResolve.utf16;
    qstringBridgeConfig.sizeCandidates = settings_.qstringResolve.size;
    if (!qstringBridge_.Initialize(qstringBridgeConfig)) {
        Logger::Write(Logger::Level::Error, u8"[Hook] 初始化 QStringBridge 失败");
        detoursHook_.Release();
        ResetAllOriginals(specs);
        return false;
    }

    Logger::SetPhase("hook.translation");
    g_writeUntranslated = settings_.writeUntranslated;
    TranslationManagerConfig translationConfig;
    translationConfig.filterChineseSourceWrites = settings_.filterChineseSourceWrites;
    TranslationManager::Configure(translationConfig);
    if (!TranslationManager::Initialize(settings_.dictionary.c_str())) {
        Logger::Write(Logger::Level::Error, L"[Hook] 初始化翻译字典失败。dictionary=%s", settings_.dictionary.c_str());
        detoursHook_.Release();
        ResetAllOriginals(specs);
        qstringBridge_.Reset();
        return false;
    }
    Logger::Write(Logger::Level::Info, L"[Hook] 已初始化翻译字典。dictionary=%s", settings_.dictionary.c_str());

    // ---- OrionUO 主程序内部文本 Hook（ClassicUO/Orion 引擎）----
    if (settings_.exeText.enabled) {
        Logger::SetPhase("hook.exe-text");

        // UI 专用字典（slot 0）先初始化，两个 Hook 点共用。
        if (!TranslationManager::InitializeNamed(0, settings_.exeText.dictionary.c_str())) {
            Logger::Write(Logger::Level::Warning,
                          L"[ExeText] UI 字典初始化失败，Hook 仍安装但不会翻译。dictionary=%s",
                          settings_.exeText.dictionary.c_str());
        } else {
            g_exeTextWriteUntranslated = settings_.exeText.writeUntranslated;
            g_exeTextDiagnostics = settings_.exeText.diagnostics;
            Logger::Write(Logger::Level::Info,
                          L"[ExeText] UI 字典已加载。dictionary=%s Diagnostics=%d",
                          settings_.exeText.dictionary.c_str(),
                          g_exeTextDiagnostics ? 1 : 0);
        }

        // Hook 点 1：CGUIText::CreateTextureW（宽字符文本 -> 纹理的汇聚点）。
        if (IsLocatorEnabled(settings_.exeText.createTextureW)) {
            std::wstring resolveError;
            void* ctwTarget = ResolveExeTextTarget(settings_.exeText, resolveError);
            if (ctwTarget == nullptr) {
                Logger::Write(Logger::Level::Warning,
                              L"[ExeText] 跳过 CreateTextureW Hook。reason=%s",
                              resolveError.c_str());
            } else {
                OriginalCreateTextureW = nullptr;
                void** originalSlot = reinterpret_cast<void**>(&OriginalCreateTextureW);
                *originalSlot = ctwTarget;
                if (!detoursHook_.Register(originalSlot, L10nBitCast<void*>(&DetourHost::CreateTextureW))) {
                    Logger::Write(L"[ExeText] 注册 CreateTextureW 失败。address=%p", ctwTarget);
                    OriginalCreateTextureW = nullptr;
                } else {
                    Logger::Write(L"[ExeText] 注册 CreateTextureW 成功。address=%p", ctwTarget);
                }
            }
        }

        // Hook 点 2：std::wstring::assign(const wchar_t*, size_t)。
        // 选项界面的字符串表文本（如 Sound and Music）实际从这里进入 wstring，
        // 这里替换源缓冲区，不受目标 wstring 容量限制，命中率最高。
        if (IsLocatorEnabled(settings_.exeText.wstringAssign)) {
            std::wstring assignError;
            void* assignTarget = ResolveExeTargetAt(
                settings_.exeText, settings_.exeText.wstringAssign, assignError);
            if (assignTarget == nullptr) {
                Logger::Write(Logger::Level::Warning,
                              L"[ExeText] 跳过 WStringAssign Hook。reason=%s",
                              assignError.c_str());
            } else {
                OriginalWStringAssign = nullptr;
                void** originalSlot = reinterpret_cast<void**>(&OriginalWStringAssign);
                *originalSlot = assignTarget;
                if (!detoursHook_.Register(originalSlot, L10nBitCast<void*>(&DetourHost::AssignWString))) {
                    Logger::Write(L"[ExeText] 注册 WStringAssign 失败。address=%p", assignTarget);
                    OriginalWStringAssign = nullptr;
                } else {
                    Logger::Write(L"[ExeText] 注册 WStringAssign 成功。address=%p", assignTarget);
                }
            }
        }
    } else {
        Logger::Write(Logger::Level::Info, L"[ExeText] 配置未启用，跳过主程序内部文本 Hook。");
    }

    Logger::SetPhase("hook.commit");
    if (!detoursHook_.Commit()) {
        Logger::Write(Logger::Level::Error, L"[Hook] 安装 Detours Hook 失败。");
        detoursHook_.Release();
        ResetAllOriginals(specs);
        qstringBridge_.Reset();
        TranslationManager::Clear();
        return false;
    }

    return true;
}

void Hook::Uninitialize() {
    detoursHook_.Release();
    ResetAllOriginals(MakeHookSpecs());
    OriginalCreateTextureW = nullptr;
    OriginalCreateTextureA = nullptr;
    OriginalWStringAssign = nullptr;
    qstringBridge_.Reset();
    TranslationManager::Clear();
    TranslationManager::ClearNamed(0);
    Logger::Write(L"[Hook] 已卸载");
}

// Detour 函数：均通过 QStringTranslation 统一完成 QString -> 翻译 -> 新 QString。
void DetourHost::DrawText3(void* pointF, const void* text, int textFlags, int justificationPadding) {
    auto* self = reinterpret_cast<HookTarget*>(this);
    SehGuard("QPainter.DrawText3", [&]() {
        Logger::Write(Logger::Level::Trace, u8"[Detour] QPainter.DrawText3 this=%p text=%p", this, text);
        try {
            auto translated = QStringTranslation(text);
            (self->*OriginalDrawText3)(pointF, translated ? translated.Get() : text, textFlags, justificationPadding);
        } catch (...) {
            Logger::Write(Logger::Level::Error, u8"[Detour] QPainter.DrawText3 C++ 异常，回退原文。");
            (self->*OriginalDrawText3)(pointF, text, textFlags, justificationPadding);
        }
    });
}

void DetourHost::DrawText4(void* rect, int flags, const void* text, void* boundingRect) {
    auto* self = reinterpret_cast<HookTarget*>(this);
    SehGuard("QPainter.DrawText4", [&]() {
        Logger::Write(Logger::Level::Trace, u8"[Detour] QPainter.DrawText4 this=%p text=%p", this, text);
        try {
            auto translated = QStringTranslation(text);
            (self->*OriginalDrawText4)(rect, flags, translated ? translated.Get() : text, boundingRect);
        } catch (...) {
            Logger::Write(Logger::Level::Error, u8"[Detour] QPainter.DrawText4 C++ 异常，回退原文。");
            (self->*OriginalDrawText4)(rect, flags, text, boundingRect);
        }
    });
}

void DetourHost::DrawText5(void* rectangle, const void* text, void* option) {
    auto* self = reinterpret_cast<HookTarget*>(this);
    SehGuard("QPainter.DrawText5", [&]() {
        Logger::Write(Logger::Level::Trace, u8"[Detour] QPainter.DrawText5 this=%p text=%p", this, text);
        try {
            auto translated = QStringTranslation(text);
            (self->*OriginalDrawText5)(rectangle, translated ? translated.Get() : text, option);
        } catch (...) {
            Logger::Write(Logger::Level::Error, u8"[Detour] QPainter.DrawText5 C++ 异常，回退原文。");
            (self->*OriginalDrawText5)(rectangle, text, option);
        }
    });
}

void DetourHost::DrawText6(void* rectangle, int flags, const void* text, void* boundingRect) {
    auto* self = reinterpret_cast<HookTarget*>(this);
    SehGuard("QPainter.DrawText6", [&]() {
        Logger::Write(Logger::Level::Trace, u8"[Detour] QPainter.DrawText6 this=%p text=%p", this, text);
        try {
            auto translated = QStringTranslation(text);
            (self->*OriginalDrawText6)(rectangle, flags, translated ? translated.Get() : text, boundingRect);
        } catch (...) {
            Logger::Write(Logger::Level::Error, u8"[Detour] QPainter.DrawText6 C++ 异常，回退原文。");
            (self->*OriginalDrawText6)(rectangle, flags, text, boundingRect);
        }
    });
}

void DetourHost::SetText(const void* text) {
    auto* self = reinterpret_cast<HookTarget*>(this);
    SehGuard("QLabel.SetText", [&]() {
        Logger::Write(Logger::Level::Trace, u8"[Detour] QLabel.SetText this=%p text=%p", this, text);
        try {
            auto translated = QStringTranslation(text);
            (self->*OriginalQLabelSetText)(translated ? translated.Get() : text);
        } catch (...) {
            Logger::Write(Logger::Level::Error, u8"[Detour] QLabel.SetText C++ 异常，回退原文。");
            (self->*OriginalQLabelSetText)(text);
        }
    });
}

void DetourHost::SetItemText(const void* text) {
    auto* self = reinterpret_cast<HookTarget*>(this);
    SehGuard("QListWidgetItem.SetText", [&]() {
        Logger::Write(Logger::Level::Trace, u8"[Detour] QListWidgetItem.SetText this=%p text=%p", this, text);
        try {
            auto translated = QStringTranslation(text);
            (self->*OriginalQListWidgetItemSetText)(translated ? translated.Get() : text);
        } catch (...) {
            Logger::Write(Logger::Level::Error, u8"[Detour] QListWidgetItem.SetText C++ 异常，回退原文。");
            (self->*OriginalQListWidgetItemSetText)(text);
        }
    });
}

void DetourHost::SetTreeItemText(int column, const void* text) {
    auto* self = reinterpret_cast<HookTarget*>(this);
    SehGuard("QTreeWidgetItem.SetText", [&]() {
        Logger::Write(Logger::Level::Trace, u8"[Detour] QTreeWidgetItem.SetText this=%p column=%d text=%p", this, column, text);
        try {
            auto translated = QStringTranslation(text);
            (self->*OriginalQTreeWidgetItemSetText)(column, translated ? translated.Get() : text);
        } catch (...) {
            Logger::Write(Logger::Level::Error, u8"[Detour] QTreeWidgetItem.SetText C++ 异常，回退原文。");
            (self->*OriginalQTreeWidgetItemSetText)(column, text);
        }
    });
}

void DetourHost::SetTitle(const void* text) {
    auto* self = reinterpret_cast<HookTarget*>(this);
    SehGuard("QWindow.SetTitle", [&]() {
        Logger::Write(Logger::Level::Trace, u8"[Detour] QWindow.SetTitle this=%p text=%p", this, text);
        try {
            auto translated = QStringTranslation(text);
            (self->*OriginalQWindowSetTitle)(translated ? translated.Get() : text);
        } catch (...) {
            Logger::Write(Logger::Level::Error, u8"[Detour] QWindow.SetTitle C++ 异常，回退原文。");
            (self->*OriginalQWindowSetTitle)(text);
        }
    });
}

void* HookedQFileDialogGetOpenFileName(
    void* outQString, void* parent, const void* caption, const void* dir,
    const void* filter, void* selectedFilter, unsigned int options) {
    void* result = nullptr;
    SehGuard("QFileDialog.GetOpenFileName", [&]() {
        Logger::Write(Logger::Level::Trace, u8"[Detour] QFileDialog.GetOpenFileName");
        try {
            auto translatedCaption = QStringTranslation(caption);
            auto translatedFilter = QStringTranslation(filter);
            result = OriginalQFileDialogGetOpenFileName(
                outQString, parent,
                translatedCaption ? translatedCaption.Get() : caption,
                dir,
                translatedFilter ? translatedFilter.Get() : filter,
                selectedFilter, options);
        } catch (...) {
            Logger::Write(Logger::Level::Error, u8"[Detour] QFileDialog.GetOpenFileName C++ 异常，回退原文。");
            result = OriginalQFileDialogGetOpenFileName(outQString, parent, caption, dir, filter, selectedFilter, options);
        }
    });
    return result;
}

void* HookedQFileDialogGetExistingDirectory(
    void* outQString, void* parent, const void* caption, const void* dir, unsigned int options) {
    void* result = nullptr;
    SehGuard("QFileDialog.GetExistingDirectory", [&]() {
        Logger::Write(Logger::Level::Trace, u8"[Detour] QFileDialog.GetExistingDirectory");
        try {
            auto translatedCaption = QStringTranslation(caption);
            result = OriginalQFileDialogGetExistingDirectory(
                outQString, parent,
                translatedCaption ? translatedCaption.Get() : caption,
                dir, options);
        } catch (...) {
            Logger::Write(Logger::Level::Error, u8"[Detour] QFileDialog.GetExistingDirectory C++ 异常，回退原文。");
            result = OriginalQFileDialogGetExistingDirectory(outQString, parent, caption, dir, options);
        }
    });
    return result;
}

void* DetourHost::FontMetricsSize(void* result, int flags, void* text, int tabStops, int* tabArray) {
    auto* self = reinterpret_cast<HookTarget*>(this);
    void* returnValue = nullptr;
    SehGuard("QFontMetrics.Size", [&]() {
        Logger::Write(Logger::Level::Trace, u8"[Detour] QFontMetrics.Size this=%p text=%p", this, text);
        try {
            // 测量场景不写回未翻译词条，避免污染字典。
            auto translated = QStringTranslation(text, false);
            returnValue = (self->*OriginalQFontMetricsSize)(
                result, flags,
                const_cast<void*>(translated ? translated.Get() : text),
                tabStops, tabArray);
        } catch (...) {
            Logger::Write(Logger::Level::Error, u8"[Detour] QFontMetrics.Size C++ 异常，回退原文。");
            returnValue = (self->*OriginalQFontMetricsSize)(result, flags, text, tabStops, tabArray);
        }
    });
    return returnValue;
}

// OrionUO 内部文本 detour：就地改写 wstring 缓冲区后调用原函数。
void DetourHost::CreateTextureW(const void* font, const void* text, const void* text2,
                                const void* width, const void* align, const void* cell) {
    auto* self = reinterpret_cast<HookTarget*>(this);
    SehGuard("CGUIText.CreateTextureW", [&]() {
        if (OriginalCreateTextureW == nullptr) {
            return;
        }

        const long callNumber = g_exeTextDiagnostics ? InterlockedIncrement(&g_exeTextCallCount) : 0;
        const bool logThisCall = g_exeTextDiagnostics &&
                                 (callNumber <= 200 || (callNumber % 1000) == 0);

        WStringView view;
        bool overwritten = false;
        const bool described = DescribeWString(text, view);
        std::wstring_view translated;
        if (described && view.size > 0) {
            translated = TranslationManager::TranslateNamed(
                0, std::wstring_view(view.data, view.size), g_exeTextWriteUntranslated);
            if (!translated.empty()) {
                overwritten = OverwriteWStringInPlace(text, view, translated);
            }
        }

        if (logThisCall) {
            const std::wstring source = (described && view.size > 0)
                                            ? std::wstring(view.data, view.size)
                                            : std::wstring();
            Logger::Write(Logger::Level::Info,
                          L"[ExeText] call#%ld this=%p text=%p described=%d size=%zu cap=%zu "
                          L"src=%.*s hit=%d written=%d",
                          callNumber, this, text, described ? 1 : 0,
                          view.size, view.capacity,
                          static_cast<int>(source.size()), source.data(),
                          translated.empty() ? 0 : 1, overwritten ? 1 : 0);
        }

        (self->*OriginalCreateTextureW)(font, text, text2, width, align, cell);
    });
}

// OrionUO 中字符串表文本统一经 std::wstring::assign(const wchar_t*, size_t) 写入。
// 这里直接替换源指针/长度，比改写目标 wstring 缓冲区更通用（不受 capacity 限制）。
void* DetourHost::AssignWString(const void* source, std::size_t length) {
    auto* self = reinterpret_cast<HookTarget*>(this);
    void* result = nullptr;
    SehGuard("WString.Assign", [&]() {
        if (OriginalWStringAssign == nullptr) {
            return;
        }

        const wchar_t* src = static_cast<const wchar_t*>(source);
        std::wstring_view translated;
        if (src != nullptr && length > 0 && length <= 4096) {
            translated = TranslationManager::TranslateNamed(
                0, std::wstring_view(src, length), g_exeTextWriteUntranslated);
        }

        if (g_exeTextDiagnostics) {
            const long callNumber = InterlockedIncrement(&g_wstringAssignCallCount);
            if (callNumber <= 200 || (callNumber % 1000) == 0) {
                const std::wstring text = (src != nullptr && length > 0)
                                              ? std::wstring(src, length)
                                              : std::wstring();
                Logger::Write(Logger::Level::Info,
                              L"[ExeText] assign#%ld this=%p len=%zu src=%.*s hit=%d",
                              callNumber, this, length,
                              static_cast<int>(text.size()), text.data(),
                              translated.empty() ? 0 : 1);
            }
        }

        if (!translated.empty()) {
            result = (self->*OriginalWStringAssign)(translated.data(), translated.size());
        } else {
            result = (self->*OriginalWStringAssign)(source, length);
        }
    });
    return result;
}

void DetourHost::CreateTextureA(const void* font, const void* text, const void* width,
                                const void* align, const void* cell) {
    auto* self = reinterpret_cast<HookTarget*>(this);
    SehGuard("CGUIText.CreateTextureA", [&]() {
        if (OriginalCreateTextureA == nullptr) {
            return;
        }
        (self->*OriginalCreateTextureA)(font, text, width, align, cell);
    });
}

static QStringBridge::ScopedQString QStringTranslation(const void* text, bool allowUntranslatedWrite) {
    if (text == nullptr) {
        return {};
    }

    int length = 0;
    const wchar_t* value = qstringBridge_.Extract(text, length);
    if (value == nullptr || length <= 0) {
        Logger::Write(Logger::Level::Trace, u8"[Translate] QString 提取失败或空串。text=%p", text);
        return {};
    }

    const bool writeUntranslated = g_writeUntranslated && allowUntranslatedWrite;
    const std::wstring_view translated = TranslationManager::Translate(
        std::wstring_view(value, static_cast<std::size_t>(length)),
        writeUntranslated
    );
    if (translated.empty()) {
        Logger::Write(Logger::Level::Trace, L"[Translate] 未命中词典，保持原文。text=%.*s",
                      length, value);
        return {};
    }

    Logger::Write(Logger::Level::Debug, L"[Translate] 命中翻译。src=%.*s dst=%.*s",
                  length, value,
                  static_cast<int>(translated.size()), translated.data());
    return qstringBridge_.CreateScoped(translated);
}
