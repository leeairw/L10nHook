#pragma once

#include <cstddef>
#include <string>

// 日志系统：支持分级、文件落盘（UTF-8，崩溃前即时写入）、DebugView 双输出。
// 所有开关来自配置文件 [Logging] 节；默认级别 Info，默认写 DLL 同目录的 L10nHook.log。
// 注意：日志写入受 SRW 锁保护，可在初始化线程与 detour 线程间安全并发调用。
namespace Logger {

enum class Level {
    Off = 0,
    Error = 1,
    Warning = 2,
    Info = 3,
    Debug = 4,
    Trace = 5,
};

struct Config {
    bool enabled = true;                 // 总开关，对应 [Logging] Enabled
    Level level = Level::Info;           // 最低输出级别
    bool toFile = true;                  // 是否写文件
    bool toDebugView = true;             // 是否输出到 DebugView
    std::wstring filePath;               // 日志文件完整路径；为空则不写文件
    std::size_t maxFileBytes = 1024u * 1024u; // 文件超过此大小后从头覆盖
};

// 运行时配置日志系统。应在 DllMain 读取配置后尽早调用。
void Configure(const Config& config);

// 设置当前阶段标签，之后每条日志都会带上该标签，便于定位崩溃发生在哪一步。
void SetPhase(const char* utf8Phase);
void SetPhase(const wchar_t* phase);

// 当前级别是否允许输出。
bool IsEnabled(Level level);

// 带级别的输出。字符串字面量请使用 L"..."（宽）或 u8"..."（UTF-8）。
void Write(Level level, const wchar_t* format, ...);
void Write(Level level, const char* utf8Format, ...);

// 兼容旧调用：默认 Info 级别。
void Write(const wchar_t* format, ...);
void Write(const char* utf8Format, ...);

// 在 __except 过滤器/块中调用，记录 SEH 异常（访问违例等），用于崩溃定位。
// tag 形如 "QLabel.SetText"，code 为 GetExceptionCode()，address 为异常地址。
void LogException(const char* tag, unsigned long code, const void* address);

// 立即刷新文件缓冲（正常正常退出时可选调用）。
void Flush();

} // namespace Logger
