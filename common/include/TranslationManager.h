#pragma once

#include <string_view>

struct TranslationManagerConfig {
    bool filterChineseSourceWrites = false;
};

class TranslationManager {
public:
    TranslationManager() = delete;

    static void Configure(const TranslationManagerConfig& config);
    static bool Initialize(const wchar_t* dictionaryName);
    static void Clear();

    static wchar_t* Translate(const wchar_t* sourceText, bool writeUntranslated);
    static char* Translate(const char* sourceText, bool writeUntranslated, unsigned int inputCodePage, unsigned int outputCodePage);
    static std::wstring_view Translate(std::wstring_view sourceText, bool writeUntranslated);

    // 具名字典：用于主程序内部文本（如 OrionUO UI）的独立字典，避免与 Qt 字典混用。
    // 未显式初始化时行为与默认字典一致。
    static bool InitializeNamed(int slot, const wchar_t* dictionaryName);
    static std::wstring_view TranslateNamed(int slot, std::wstring_view sourceText, bool writeUntranslated);
    static void ClearNamed(int slot);
};
