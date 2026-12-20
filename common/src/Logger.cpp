#include "Logger.h"

#include "Encoding.h"

#include <Windows.h>

#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

namespace {

SRWLOCK g_lock = SRWLOCK_INIT;
Logger::Config g_config;
HANDLE g_file = INVALID_HANDLE_VALUE;
std::string g_phase = "init";

const char* LevelName(Logger::Level level) {
    switch (level) {
        case Logger::Level::Error:   return "ERROR";
        case Logger::Level::Warning: return "WARN";
        case Logger::Level::Info:    return "INFO";
        case Logger::Level::Debug:   return "DEBUG";
        case Logger::Level::Trace:   return "TRACE";
        case Logger::Level::Off:
        default:                     return "OFF";
    }
}

// 生成时间戳前缀：2026-12-19 11:25:08.123
std::string Timestamp() {
    SYSTEMTIME st = {};
    GetLocalTime(&st);
    char buffer[48] = {};
    _snprintf_s(buffer, sizeof(buffer), _TRUNCATE,
                "%04d-%02d-%02d %02d:%02d:%02d.%03d",
                st.wYear, st.wMonth, st.wDay,
                st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    return buffer;
}

bool FormatWide(const wchar_t* format, va_list args, std::wstring& output) {
    output.clear();
    if (format == nullptr) {
        return false;
    }

    va_list countArgs;
    va_copy(countArgs, args);
    const int length = _vscwprintf(format, countArgs);
    va_end(countArgs);
    if (length < 0) {
        return false;
    }

    std::vector<wchar_t> buffer(static_cast<std::size_t>(length) + 1);
    const int written = vswprintf_s(buffer.data(), buffer.size(), format, args);
    if (written < 0) {
        return false;
    }

    output.assign(buffer.data(), static_cast<std::size_t>(written));
    return true;
}

bool FormatUtf8(const char* format, va_list args, std::string& output) {
    output.clear();
    if (format == nullptr) {
        return false;
    }

    va_list countArgs;
    va_copy(countArgs, args);
    const int length = _vscprintf(format, countArgs);
    va_end(countArgs);
    if (length < 0) {
        return false;
    }

    std::vector<char> buffer(static_cast<std::size_t>(length) + 1);
    const int written = vsnprintf_s(buffer.data(), buffer.size(), _TRUNCATE, format, args);
    if (written < 0) {
        return false;
    }

    output.assign(buffer.data(), static_cast<std::size_t>(written));
    return true;
}

void CloseFileLocked() {
    if (g_file != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(g_file);
        CloseHandle(g_file);
        g_file = INVALID_HANDLE_VALUE;
    }
}

void OpenFileLocked() {
    if (!g_config.enabled || !g_config.toFile || g_config.filePath.empty()) {
        return;
    }

    g_file = CreateFileW(
        g_config.filePath.c_str(),
        FILE_APPEND_DATA | SYNCHRONIZE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH,
        nullptr
    );

    if (g_file != INVALID_HANDLE_VALUE) {
        // 追加模式：定位到末尾。若文件已超过上限，截断从头写。
        LARGE_INTEGER size = {};
        if (GetFileSizeEx(g_file, &size) && size.QuadPart >= 0 &&
            static_cast<unsigned long long>(size.QuadPart) > g_config.maxFileBytes) {
            SetFilePointerEx(g_file, LARGE_INTEGER{}, nullptr, FILE_BEGIN);
            SetEndOfFile(g_file);
        } else {
            SetFilePointerEx(g_file, LARGE_INTEGER{}, nullptr, FILE_END);
        }

        const char banner[] =
            "\r\n===== L10nHook log opened =====\r\n";
        DWORD written = 0;
        WriteFile(g_file, banner, static_cast<DWORD>(sizeof(banner) - 1), &written, nullptr);
        FlushFileBuffers(g_file);
    }
}

// 实际写出一行。调用方需持有 g_lock。
void EmitLineLocked(Logger::Level level, const std::string& message) {
    if (!g_config.enabled || !g_config.toDebugView) {
        // DebugView 关闭时仍可能写文件，故不在此提前返回。
    }

    std::string line;
    line.reserve(message.size() + 160);
    line += "[";
    line += Timestamp();
    line += "][pid=";
    line += std::to_string(GetCurrentProcessId());
    line += " tid=";
    line += std::to_string(GetCurrentThreadId());
    line += "][";
    line += LevelName(level);
    line += "][";
    line += g_phase;
    line += "] ";
    line += message;
    line += "\r\n";

    if (g_config.toDebugView) {
        const wchar_t* wide = Encoding::Utf8ToUtf16(line.c_str());
        if (wide != nullptr) {
            OutputDebugStringW(wide);
        }
    }

    if (g_file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        // FILE_FLAG_WRITE_THROUGH 保证写入即刻落盘，进程崩溃也不会丢失。
        WriteFile(g_file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
        FlushFileBuffers(g_file);
    }
}

} // namespace

namespace Logger {

void Configure(const Config& config) {
    AcquireSRWLockExclusive(&g_lock);
    CloseFileLocked();
    g_config = config;
    if (g_config.enabled && g_config.toFile && !g_config.filePath.empty()) {
        OpenFileLocked();
        const char header[] = "[Logging] configured";
        if (g_file != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            std::string line = "[";
            line += Timestamp();
            line += "][INFO][config] ";
            line += header;
            line += " level=";
            line += LevelName(g_config.level);
            line += " file=";
            const char* pathUtf8 = Encoding::Utf16ToUtf8(g_config.filePath.c_str());
            line += pathUtf8 != nullptr ? pathUtf8 : "<invalid>";
            line += "\r\n";
            WriteFile(g_file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
            FlushFileBuffers(g_file);
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
}

void SetPhase(const char* utf8Phase) {
    AcquireSRWLockExclusive(&g_lock);
    g_phase = utf8Phase != nullptr ? utf8Phase : "";
    ReleaseSRWLockExclusive(&g_lock);
}

void SetPhase(const wchar_t* phase) {
    const char* utf8 = phase != nullptr ? Encoding::Utf16ToUtf8(phase) : nullptr;
    SetPhase(utf8 != nullptr ? utf8 : "");
}

bool IsEnabled(Level level) {
    const bool enabled = g_config.enabled && level != Level::Off;
    return enabled && static_cast<int>(level) <= static_cast<int>(g_config.level);
}

void Write(Level level, const wchar_t* format, ...) {
    if (!IsEnabled(level)) {
        return;
    }

    va_list args;
    va_start(args, format);
    std::wstring wideMessage;
    const bool formatted = FormatWide(format, args, wideMessage);
    va_end(args);

    if (!formatted) {
        return;
    }
    const char* utf8 = Encoding::Utf16ToUtf8(wideMessage.c_str());
    if (utf8 == nullptr) {
        return;
    }

    AcquireSRWLockExclusive(&g_lock);
    EmitLineLocked(level, utf8);
    ReleaseSRWLockExclusive(&g_lock);
}

void Write(Level level, const char* utf8Format, ...) {
    if (!IsEnabled(level)) {
        return;
    }

    va_list args;
    va_start(args, utf8Format);
    std::string message;
    const bool formatted = FormatUtf8(utf8Format, args, message);
    va_end(args);

    if (!formatted) {
        return;
    }

    AcquireSRWLockExclusive(&g_lock);
    EmitLineLocked(level, message);
    ReleaseSRWLockExclusive(&g_lock);
}

void Write(const wchar_t* format, ...) {
    if (!IsEnabled(Level::Info)) {
        return;
    }

    va_list args;
    va_start(args, format);
    std::wstring wideMessage;
    const bool formatted = FormatWide(format, args, wideMessage);
    va_end(args);

    if (!formatted) {
        return;
    }
    const char* utf8 = Encoding::Utf16ToUtf8(wideMessage.c_str());
    if (utf8 == nullptr) {
        return;
    }

    AcquireSRWLockExclusive(&g_lock);
    EmitLineLocked(Level::Info, utf8);
    ReleaseSRWLockExclusive(&g_lock);
}

void Write(const char* utf8Format, ...) {
    if (!IsEnabled(Level::Info)) {
        return;
    }

    va_list args;
    va_start(args, utf8Format);
    std::string message;
    const bool formatted = FormatUtf8(utf8Format, args, message);
    va_end(args);

    if (!formatted) {
        return;
    }

    AcquireSRWLockExclusive(&g_lock);
    EmitLineLocked(Level::Info, message);
    ReleaseSRWLockExclusive(&g_lock);
}

void LogException(const char* tag, unsigned long code, const void* address) {
    if (!IsEnabled(Logger::Level::Error)) {
        return;
    }
    char message[512] = {};
    _snprintf_s(message, sizeof(message), _TRUNCATE,
                "SEH 异常 | 位置=%s | code=0x%08lX | address=%p",
                tag != nullptr ? tag : "?", code, address);
    AcquireSRWLockExclusive(&g_lock);
    EmitLineLocked(Logger::Level::Error, message);
    ReleaseSRWLockExclusive(&g_lock);
}

void Flush() {
    AcquireSRWLockExclusive(&g_lock);
    if (g_file != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(g_file);
    }
    ReleaseSRWLockExclusive(&g_lock);
}

} // namespace Logger
