#include "Config.h"

#include "Encoding.h"

#include <Windows.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cwctype>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

using KeyValue = std::pair<std::wstring, std::wstring>;
using Section = std::vector<KeyValue>;

std::wstring Trim(const std::wstring& text) {
    const auto isSpace = [](wchar_t c) { return std::iswspace(c) != 0; };
    size_t begin = 0;
    while (begin < text.size() && isSpace(text[begin])) {
        ++begin;
    }
    size_t end = text.size();
    while (end > begin && isSpace(text[end - 1])) {
        --end;
    }
    return text.substr(begin, end - begin);
}

std::wstring ToLower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return text;
}

bool ParseBool(const std::wstring& value, bool fallback) {
    const std::wstring normalized = ToLower(Trim(value));
    if (normalized == L"1" || normalized == L"true" || normalized == L"yes" || normalized == L"on") {
        return true;
    }
    if (normalized == L"0" || normalized == L"false" || normalized == L"no" || normalized == L"off") {
        return false;
    }
    return fallback;
}

// 解析日志级别：数字 0-5 或名称（大小写不敏感）。
int ParseLogLevel(const std::wstring& value, int fallback) {
    const std::wstring normalized = ToLower(Trim(value));
    if (normalized == L"off" || normalized == L"0") return 0;
    if (normalized == L"error" || normalized == L"1") return 1;
    if (normalized == L"warning" || normalized == L"warn" || normalized == L"2") return 2;
    if (normalized == L"info" || normalized == L"3") return 3;
    if (normalized == L"debug" || normalized == L"4") return 4;
    if (normalized == L"trace" || normalized == L"5") return 5;

    if (!normalized.empty()) {
        wchar_t* end = nullptr;
        const long parsed = std::wcstol(normalized.c_str(), &end, 10);
        if (end != nullptr && *end == L'\0' && parsed >= 0 && parsed <= 5) {
            return static_cast<int>(parsed);
        }
    }
    return fallback;
}

unsigned long long ParseSize(const std::wstring& value, unsigned long long fallback) {
    const std::wstring normalized = Trim(value);
    if (normalized.empty()) {
        return fallback;
    }
    wchar_t* end = nullptr;
    const unsigned long long parsed = std::wcstoull(normalized.c_str(), &end, 0);
    if (end == nullptr || *end != L'\0') {
        return fallback;
    }
    return parsed;
}

bool IsCommentOrEmpty(const std::wstring& line) {
    const std::wstring trimmed = Trim(line);
    return trimmed.empty() || trimmed[0] == L';' || trimmed[0] == L'#';
}

// 把多行 INI 解析为 section -> key/value 列表。键名大小写不敏感，允许重复键。
void ParseIni(const std::wstring& content, std::unordered_map<std::wstring, Section>& sections) {
    std::wistringstream stream(content);
    std::wstring line;
    std::wstring currentSection;
    sections[ToLower(L"General")];

    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == L'\r') {
            line.pop_back();
        }
        if (IsCommentOrEmpty(line)) {
            continue;
        }

        const std::wstring trimmed = Trim(line);
        if (trimmed.front() == L'[' && trimmed.back() == L']') {
            currentSection = ToLower(Trim(trimmed.substr(1, trimmed.size() - 2)));
            sections[currentSection];
            continue;
        }

        const size_t equals = trimmed.find(L'=');
        if (equals == std::wstring::npos) {
            continue;
        }

        const std::wstring key = ToLower(Trim(trimmed.substr(0, equals)));
        const std::wstring value = Trim(trimmed.substr(equals + 1));
        if (key.empty()) {
            continue;
        }

        sections[currentSection].push_back({key, value});
    }
}

const std::wstring* FindFirst(const std::unordered_map<std::wstring, Section>& sections,
                              const wchar_t* section, const wchar_t* key) {
    const auto sectionIt = sections.find(ToLower(section));
    if (sectionIt == sections.end()) {
        return nullptr;
    }
    for (const KeyValue& pair : sectionIt->second) {
        if (pair.first == ToLower(key)) {
            return &pair.second;
        }
    }
    return nullptr;
}

std::wstring GetString(const std::unordered_map<std::wstring, Section>& sections,
                       const wchar_t* section, const wchar_t* key, const std::wstring& fallback) {
    const std::wstring* value = FindFirst(sections, section, key);
    return value != nullptr ? *value : fallback;
}

bool GetBool(const std::unordered_map<std::wstring, Section>& sections,
             const wchar_t* section, const wchar_t* key, bool fallback) {
    const std::wstring* value = FindFirst(sections, section, key);
    return value != nullptr ? ParseBool(*value, fallback) : fallback;
}

std::vector<std::wstring> SplitList(const std::wstring& value, wchar_t separator) {
    std::vector<std::wstring> result;
    size_t offset = 0;
    while (offset <= value.size()) {
        const size_t found = value.find(separator, offset);
        const size_t end = found == std::wstring::npos ? value.size() : found;
        const std::wstring item = Trim(value.substr(offset, end - offset));
        if (!item.empty()) {
            result.push_back(item);
        }
        if (found == std::wstring::npos) {
            break;
        }
        offset = found + 1;
    }
    return result;
}

// 解析一条 QString ABI 解析候选。
// 语法：export:<符号名> / pattern:<特征码> / pattern@<偏移>:<特征码>（偏移支持 0x 十六进制）；
// 无前缀时默认按导出名处理。
bool ParseResolveSpec(const std::wstring& text, QStringBridge::ResolveSpec& out) {
    const std::wstring trimmed = Trim(text);
    if (trimmed.empty()) {
        return false;
    }

    QStringBridge::ResolveSpec spec;
    const std::wstring exportPrefix = ToLower(L"export:");
    const std::wstring patternWord = ToLower(L"pattern");
    size_t colon = std::wstring::npos;

    if (trimmed.size() >= patternWord.size() &&
        ToLower(trimmed.substr(0, patternWord.size())) == patternWord) {
        colon = trimmed.find(L':', patternWord.size());
        if (colon == std::wstring::npos) {
            return false;
        }
        spec.kind = QStringBridge::ResolveSpec::Kind::Pattern;
        const std::wstring suffix = trimmed.substr(patternWord.size(), colon - patternWord.size());
        if (!suffix.empty()) {
            if (suffix.front() != L'@' || suffix.size() == 1) {
                return false;
            }
            wchar_t* end = nullptr;
            const long long parsed = std::wcstoll(suffix.c_str() + 1, &end, 0);
            if (end == nullptr || *end != L'\0') {
                return false;
            }
            spec.offset = static_cast<std::ptrdiff_t>(parsed);
        }
    } else if (trimmed.size() >= exportPrefix.size() &&
               ToLower(trimmed.substr(0, exportPrefix.size())) == exportPrefix) {
        colon = exportPrefix.size() - 1;
        spec.kind = QStringBridge::ResolveSpec::Kind::Export;
    } else {
        spec.kind = QStringBridge::ResolveSpec::Kind::Export;
    }

    const std::wstring payload = colon == std::wstring::npos ? trimmed : Trim(trimmed.substr(colon + 1));
    if (payload.empty()) {
        return false;
    }
    const char* utf8 = Encoding::Utf16ToUtf8(payload.c_str());
    if (utf8 == nullptr) {
        return false;
    }
    spec.value = utf8;
    out = std::move(spec);
    return true;
}

// 读取指定节中所有 key 对应的候选，保留书写顺序。
std::vector<QStringBridge::ResolveSpec> ParseResolveList(
    const std::unordered_map<std::wstring, Section>& sections,
    const wchar_t* sectionName,
    const wchar_t* key) {
    std::vector<QStringBridge::ResolveSpec> result;
    const auto it = sections.find(ToLower(sectionName));
    if (it == sections.end()) {
        return result;
    }
    const std::wstring loweredKey = ToLower(key);
    for (const KeyValue& pair : it->second) {
        if (pair.first != loweredKey) {
            continue;
        }
        QStringBridge::ResolveSpec spec;
        if (ParseResolveSpec(pair.second, spec)) {
            result.push_back(std::move(spec));
        }
    }
    return result;
}

void StripUtf8Bom(std::string& text) {
    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }
}

// 获取当前 DLL 所在目录。
std::wstring GetSelfDirectory() {
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&Config::Load), &self)) {
        return {};
    }
    wchar_t path[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(self, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return {};
    }
    const std::wstring full(path, length);
    const size_t slash = full.find_last_of(L"\\/");
    return slash != std::wstring::npos ? full.substr(0, slash + 1) : std::wstring{};
}

} // namespace

namespace Config {

std::wstring DefaultPath() {
    return GetSelfDirectory() + L"L10nHook.ini";
}

std::wstring ResolvePath(const std::wstring& path) {
    if (path.empty()) {
        return path;
    }
    // 绝对路径（盘符 或 UNC）原样返回。
    if (path.size() >= 2 &&
        ((path[1] == L':' && std::iswalpha(path[0])) ||
         (path[0] == L'\\' && path[1] == L'\\'))) {
        return path;
    }
    return GetSelfDirectory() + path;
}

bool Load(const wchar_t* path, Settings& out, std::wstring* error) {
    // 以内置默认值起步；文件不存在也视为成功。
    out = Settings{};
    out.allowedProcesses = {L"ida.exe", L"ida64.exe"};

    if (path == nullptr || path[0] == L'\0') {
        return true;
    }

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        // 配置文件可选：缺失时完全使用内置默认值。
        return true;
    }

    std::ostringstream buffer;
    buffer << file.rdbuf();
    std::string utf8 = buffer.str();
    StripUtf8Bom(utf8);

    const wchar_t* wide = Encoding::Utf8ToUtf16(utf8.c_str());
    if (wide == nullptr && !utf8.empty()) {
        if (error != nullptr) {
            *error = L"配置文件不是有效的 UTF-8 文本";
        }
        return false;
    }

    std::unordered_map<std::wstring, Section> sections;
    ParseIni(wide != nullptr ? wide : L"", sections);

    // [General]
    out.enabled = GetBool(sections, L"General", L"Enabled", out.enabled);
    out.processFilter = GetBool(sections, L"General", L"ProcessFilter", out.processFilter);
    out.asyncInit = GetBool(sections, L"General", L"AsyncInit", out.asyncInit);
    out.debugLog = GetBool(sections, L"General", L"DebugLog", out.debugLog);
    const std::wstring* processes = FindFirst(sections, L"General", L"AllowedProcesses");
    if (processes != nullptr) {
        out.allowedProcesses = SplitList(*processes, L',');
    }

    // [Logging]
    // 旧的 General.DebugLog=false 仍在总开关层生效（用于兼容旧配置）。
    out.logging.enabled = GetBool(sections, L"Logging", L"Enabled", out.debugLog);
    out.logging.level = ParseLogLevel(
        FindFirst(sections, L"Logging", L"Level") != nullptr
            ? *FindFirst(sections, L"Logging", L"Level")
            : L"Info",
        out.logging.level);
    out.logging.toFile = GetBool(sections, L"Logging", L"ToFile", out.logging.toFile);
    out.logging.toDebugView = GetBool(sections, L"Logging", L"ToDebugView", out.logging.toDebugView);
    out.logging.file = GetString(sections, L"Logging", L"File", out.logging.file);
    const std::wstring* maxBytes = FindFirst(sections, L"Logging", L"MaxFileBytes");
    if (maxBytes != nullptr) {
        out.logging.maxFileBytes = static_cast<std::size_t>(
            ParseSize(*maxBytes, static_cast<unsigned long long>(out.logging.maxFileBytes)));
    }

    // [Qt]
    out.qtCoreModule = GetString(sections, L"Qt", L"CoreModule", out.qtCoreModule);

    // [QString.x64] / [QString.x86]：按当前编译架构读取对应节。
#if defined(_WIN64)
    const wchar_t* const qstringSection = L"QString.x64";
#else
    const wchar_t* const qstringSection = L"QString.x86";
#endif
    out.qstringResolve.constructor = ParseResolveList(sections, qstringSection, L"Constructor");
    out.qstringResolve.destructor = ParseResolveList(sections, qstringSection, L"Destructor");
    out.qstringResolve.utf16 = ParseResolveList(sections, qstringSection, L"Utf16");
    out.qstringResolve.size = ParseResolveList(sections, qstringSection, L"Size");

    // [Translation]
    out.dictionary = GetString(sections, L"Translation", L"Dictionary", out.dictionary);
    out.filterChineseSourceWrites = GetBool(
        sections, L"Translation", L"FilterChineseSourceWrites", out.filterChineseSourceWrites);
    out.writeUntranslated = GetBool(
        sections, L"Translation", L"WriteUntranslated", out.writeUntranslated);

    // [ExeText] 主程序内部文本渲染 Hook。
    out.exeText.enabled = GetBool(sections, L"ExeText", L"Enabled", out.exeText.enabled);
    out.exeText.module = GetString(sections, L"ExeText", L"Module", out.exeText.module);
    out.exeText.dictionary = GetString(sections, L"ExeText", L"Dictionary", out.exeText.dictionary);
    out.exeText.writeUntranslated = GetBool(
        sections, L"ExeText", L"WriteUntranslated", out.exeText.writeUntranslated);
    out.exeText.diagnostics = GetBool(
        sections, L"ExeText", L"Diagnostics", out.exeText.diagnostics);
    // 定位配置的通用读取助手（键名大小写不敏感由 FindFirst 保证）。
    auto readLocatorU64 = [&](const wchar_t* key, unsigned long long& dst) {
        const std::wstring* v = FindFirst(sections, L"ExeText", key);
        if (v != nullptr) {
            dst = ParseSize(*v, dst);
        }
    };
    auto readLocatorInt = [&](const wchar_t* key, int& dst) {
        const std::wstring* v = FindFirst(sections, L"ExeText", key);
        if (v != nullptr) {
            dst = static_cast<int>(ParseSize(*v, static_cast<unsigned long long>(dst)));
        }
    };
    auto readLocatorStr = [&](const wchar_t* key, std::string& dst) {
        const std::wstring* v = FindFirst(sections, L"ExeText", key);
        if (v != nullptr) {
            const char* utf8 = Encoding::Utf16ToUtf8(v->c_str());
            if (utf8 != nullptr) {
                dst = utf8;
            }
        }
    };

    // CreateTextureW 定位（旧键名 Rva/EntryBytes 保持兼容）。
    readLocatorU64(L"Rva", out.exeText.createTextureW.rva);
    readLocatorStr(L"EntryBytes", out.exeText.createTextureW.entryBytes);
    readLocatorStr(L"Signature", out.exeText.createTextureW.signature);
    readLocatorU64(L"SignatureOffset", out.exeText.createTextureW.signatureOffset);
    readLocatorInt(L"SignatureIndex", out.exeText.createTextureW.signatureIndex);

    // 镜像大小校验（签名搜索命中时跳过；仅固定 RVA 模式用于防错位）。
    readLocatorU64(L"SizeOfImage", out.exeText.sizeOfImage);

    // WStringAssign 定位（旧键名 AssignRva/AssignEntryBytes 保持兼容）。
    readLocatorU64(L"AssignRva", out.exeText.wstringAssign.rva);
    readLocatorStr(L"AssignEntryBytes", out.exeText.wstringAssign.entryBytes);
    readLocatorStr(L"AssignSignature", out.exeText.wstringAssign.signature);
    readLocatorU64(L"AssignSignatureOffset", out.exeText.wstringAssign.signatureOffset);
    readLocatorInt(L"AssignSignatureIndex", out.exeText.wstringAssign.signatureIndex);

    // [Hook.<Name>] 以及 [Hooks] 中的 Enabled 全局开关。
    const bool hooksGloballyEnabled = GetBool(sections, L"Hooks", L"Enabled", true);
    for (const auto& entry : sections) {
        const std::wstring& sectionName = entry.first;
        const std::wstring prefix = ToLower(L"hook.");
        if (sectionName.compare(0, prefix.size(), prefix) != 0) {
            continue;
        }

        const std::wstring hookName = sectionName.substr(prefix.size());
        if (hookName.empty()) {
            continue;
        }

        HookOptions options;
        options.enabled = hooksGloballyEnabled &&
                          GetBool(sections, sectionName.c_str(), L"Enabled", true);

        for (const KeyValue& pair : entry.second) {
            if (pair.first != L"candidate") {
                continue;
            }
            Config::Candidate candidate;
            const size_t pipe = pair.second.find(L'|');
            if (pipe == std::wstring::npos) {
                continue;
            }
            const std::wstring moduleName = Trim(pair.second.substr(0, pipe));
            const std::wstring symbol = Trim(pair.second.substr(pipe + 1));
            if (moduleName.empty() || symbol.empty()) {
                continue;
            }
            const char* utf8Symbol = Encoding::Utf16ToUtf8(symbol.c_str());
            if (utf8Symbol == nullptr) {
                continue;
            }
            candidate.module = moduleName;
            candidate.symbol = utf8Symbol;
            options.candidates.push_back(std::move(candidate));
        }
        options.hasCandidateOverride = !options.candidates.empty();
        out.hooks[hookName] = std::move(options);
    }

    return true;
}

const HookOptions* FindHook(const Settings& settings, const wchar_t* name) {
    if (name == nullptr) {
        return nullptr;
    }
    const auto it = settings.hooks.find(ToLower(name));
    return it != settings.hooks.end() ? &it->second : nullptr;
}

} // namespace Config
