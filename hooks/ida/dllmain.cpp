#include <windows.h>
#include "Config.h"
#include "Logger.h"
#include "Hook.h"

#include <cstdio>

// 编译期兜底：配置文件缺失或字段无效时使用。
// 实际行为以 DLL 同目录 L10nHook.ini 为准。
#ifndef XPROXY_ENABLE_ASYNC_INIT
#define XPROXY_ENABLE_ASYNC_INIT 1
#endif

#ifndef XPROXY_ENABLE_PROCESS_FILTER
#define XPROXY_ENABLE_PROCESS_FILTER 1
#endif

static Config::Settings g_settings;

static bool IsAllowedProcess() {
    wchar_t path[MAX_PATH] = {0};
    const DWORD len = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return false;
    }

    const wchar_t* fileName = path;
    for (const wchar_t* p = path; *p; ++p) {
        if (*p == L'\\' || *p == L'/') {
            fileName = p + 1;
        }
    }

    for (const std::wstring& allowed : g_settings.allowedProcesses) {
        if (allowed == fileName || _wcsicmp(fileName, allowed.c_str()) == 0) {
            return true;
        }
    }
    return false;
}

// 把配置层的日志设置转换为 Logger 配置。必须在任何日志调用之前执行。
static void ConfigureLogger() {
    Logger::Config config;
    config.enabled = g_settings.logging.enabled && g_settings.debugLog;
    config.level = static_cast<Logger::Level>(g_settings.logging.level);
    config.toFile = g_settings.logging.toFile;
    config.toDebugView = g_settings.logging.toDebugView;
    if (!g_settings.logging.file.empty()) {
        config.filePath = Config::ResolvePath(g_settings.logging.file);
    }
    config.maxFileBytes = g_settings.logging.maxFileBytes;
    Logger::Configure(config);
}

// 进程内单例守卫。
// version.dll 与 winmm.dll 两个代理各自编译了一份完整的 Hook + Detours 代码，
// 当目标程序同时加载两者时，会出现两个独立初始化线程并发执行 Hook::Initialize()，
// 对同一批 Qt 函数地址重复 DetourAttach，并让两份静态链接的 Detours 同时改写函数入口
// 与事务状态，导致确定性 0xC0000005 崩溃（VERSION.dll 内）。
// 用带 PID 的命名 Mutex 保证整个进程只有一个代理真正安装 Hook，另一个只做 API 转发。
static bool TryBecomeHookOwner() {
    wchar_t guardName[96];
    swprintf_s(guardName, L"Local\\L10nHook_InitGuard_%lu", GetCurrentProcessId());

    HANDLE guard = CreateMutexW(nullptr, TRUE, guardName);
    if (guard == nullptr) {
        Logger::Write(Logger::Level::Error, u8"[Entry] 创建初始化守卫失败，跳过 Hook 安装。");
        return false;
    }

    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        // 另一个代理已持有守卫。关闭本线程引用后退出竞争，不安装 Hook。
        CloseHandle(guard);
        Logger::Write(Logger::Level::Info,
                      u8"[Entry] 进程内已有代理负责 Hook，本代理仅作 API 转发。");
        return false;
    }

    // 成为 owner：保持 guard 句柄不关闭（进程退出时由系统回收），
    // 使另一个代理始终拿不到所有权，避免重复初始化。
    return true;
}

static DWORD Initialize() {
    Logger::SetPhase("initialize");
    Logger::Write(Logger::Level::Info, u8"[Entry] 开始初始化进程 pid=%u", GetCurrentProcessId());

    if (!g_settings.enabled) {
        Logger::Write(Logger::Level::Info, u8"[Entry] 配置中已禁用 Hook，跳过初始化。");
        return 0;
    }

    if (!TryBecomeHookOwner()) {
        return 0;
    }

    Logger::SetPhase("hook.initialize");
    if (!Hook::Initialize()) {
        Logger::Write(Logger::Level::Error, u8"[Entry] Hook 初始化失败，未安装任何 Hook。");
        return 1;
    }

    Logger::SetPhase("running");
    Logger::Write(Logger::Level::Info, u8"[Entry] 初始化完成，Hook 已就绪。");
    return 0;
}

static void Uninitialize() {
    Hook::Uninitialize();
}

#if XPROXY_ENABLE_ASYNC_INIT
static DWORD WINAPI InitializeThreadProc(PVOID lpThreadParameter) {
    HMODULE selfHold = static_cast<HMODULE>(lpThreadParameter);
    if (selfHold != nullptr) {
        FreeLibraryAndExitThread(selfHold, Initialize());
    }
    return Initialize();
}
#endif

BOOL APIENTRY DllMain(HMODULE hModule, DWORD dwReason, PVOID lpReserved) {
    switch (dwReason) {
        case DLL_PROCESS_ATTACH: {
            // 读配置并据此决定是否继续：无注册表依赖。
            const std::wstring configPath = Config::DefaultPath();
            const bool configLoaded = Config::Load(configPath.c_str(), g_settings);
            ConfigureLogger();
            Logger::Write(Logger::Level::Info,
                          u8"[Entry] DLL_PROCESS_ATTACH 配置加载=%d 路径=%ls",
                          configLoaded ? 1 : 0, configPath.c_str());

#if XPROXY_ENABLE_PROCESS_FILTER
            if (g_settings.processFilter && !IsAllowedProcess()) {
                Logger::Write(Logger::Level::Info,
                              u8"[Entry] 进程不在白名单，卸载代理 DLL。");
                return FALSE;
            }
#endif
            DisableThreadLibraryCalls(hModule);

#if XPROXY_ENABLE_ASYNC_INIT
            if (g_settings.asyncInit) {
                Logger::Write(Logger::Level::Info, u8"[Entry] 采用异步初始化，创建工作线程。");
                HMODULE selfHold = nullptr;
                const DWORD selfHoldFlags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS;
                if (!GetModuleHandleExW(selfHoldFlags, reinterpret_cast<LPCWSTR>(&DllMain), &selfHold)) {
                    Logger::Write(Logger::Level::Error, u8"[Entry] GetModuleHandleExW 失败。");
                    return FALSE;
                }
                HANDLE initThread = CreateThread(nullptr, 0, InitializeThreadProc, selfHold, 0, nullptr);
                if (!initThread) {
                    Logger::Write(Logger::Level::Error, u8"[Entry] CreateThread 失败。");
                    FreeLibrary(selfHold);
                    return FALSE;
                }
                CloseHandle(initThread);
            } else {
                Logger::Write(Logger::Level::Info, u8"[Entry] 采用同步初始化。");
                if (Initialize() != 0) {
                    return FALSE;
                }
            }
#else
            if (Initialize() != 0) {
                return FALSE;
            }
#endif
            break;
        }

        case DLL_PROCESS_DETACH: {
            if (lpReserved != nullptr) {
                break;
            }
            Logger::SetPhase("shutdown");
            Logger::Write(Logger::Level::Info, u8"[Entry] DLL_PROCESS_DETACH 开始卸载。");
            Uninitialize();
            Logger::Flush();
            break;
        }

        case DLL_THREAD_ATTACH:
        case DLL_THREAD_DETACH:
            break;
    }
    return TRUE;
}
