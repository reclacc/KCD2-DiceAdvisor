// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

#include <filesystem>
#ifdef DICE_ADVISOR_V13
#include <algorithm>
#include "advisor_options.h"
#endif

#include "KCSEAPI.h"
#include "dice_probe.h"

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {
constexpr DWORD targetTimestamp = 0x6A350E20;
constexpr uint32_t targetVersion = 0x01050600;
constexpr uint32_t loaderVersion = 1;

std::filesystem::path logDirectory;
KCSE::ITaskInterface* tasks = nullptr;

std::filesystem::path modulePath(HMODULE module)
{
    wchar_t path[32768];
    const DWORD length = GetModuleFileNameW(module, path, ARRAYSIZE(path));
    if (length == 0 || length == ARRAYSIZE(path)) {
        return {};
    }
    return std::filesystem::path(std::wstring_view(path, length));
}

bool append(const wchar_t* name, const char* data, DWORD size)
{
    const auto path = logDirectory / name;
    const HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    const bool success = WriteFile(file, data, size, &written, nullptr) && written == size;
    CloseHandle(file);
    return success;
}

}

bool recordProbe(const char* event, const char* jsonFields) noexcept
{
    try {
        SYSTEMTIME time{};
        GetSystemTime(&time);
        char utc[32];
        sprintf_s(utc, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
                  time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute,
                  time.wSecond, time.wMilliseconds);
        char line[4096];
        const int length = sprintf_s(line, "%s pid=%lu tid=%lu %s\n", utc,
                                     GetCurrentProcessId(), GetCurrentThreadId(), event);
        const bool logged = append(L"kcd2_dice_advisor.log", line, length);
        const int jsonLength = sprintf_s(line,
            "{\"schema\":1,\"utc\":\"%s\",\"pid\":%lu,\"tid\":%lu,\"event\":\"%s\"%s}\n",
            utc, GetCurrentProcessId(), GetCurrentThreadId(), event, jsonFields);
        return append(L"kcd2_dice_advisor.jsonl", line, jsonLength) && logged;
    } catch (...) {
        OutputDebugStringW(L"KCD2 Dice Advisor: diagnostic logging failed\n");
        return false;
    }
}

namespace {
bool telemetryResolved = false;

void monitorFrame() noexcept
{
    if (dice::endFrame()) {
        try {
            tasks->AddTask(monitorFrame);
        } catch (...) {
            dice::stopMonitoring();
            recordProbe("dice_monitor_enqueue_failed");
        }
    }
}

bool targetGame()
{
    const HMODULE module = GetModuleHandleW(L"WHGame.dll");
    if (!module || modulePath(module).parent_path().filename() !=
                       L"Win64MasterMasterSteamPGO") {
        return false;
    }
    // WHGame.dll is a loaded PE image. Read only the loader-mapped PE headers.
    const auto* base = reinterpret_cast<const unsigned char*>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < sizeof(*dos) ||
        dos->e_lfanew > 4096 - sizeof(IMAGE_NT_HEADERS64)) {
        return false;
    }
    const auto* pe = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    return pe->Signature == IMAGE_NT_SIGNATURE &&
           pe->FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
           pe->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
           pe->FileHeader.TimeDateStamp == targetTimestamp;
}

void onMessage(KCSE::Message* message) noexcept
{
    if (!message) {
        return;
    }
    switch (message->type) {
    case KCSE::IMessagingInterface::kMessage_AllPluginsLoaded:
        recordProbe("all_plugins_loaded");
        try {
            tasks->AddTask([] {
                recordProbe("post_update_reached");
                if (telemetryResolved && dice::start()) {
                    monitorFrame();
                }
            });
        } catch (...) {
            recordProbe("post_update_enqueue_failed");
        }
        break;
    case KCSE::IMessagingInterface::kMessage_PreDataLoaded:
        recordProbe("pre_data_loaded");
        break;
    case KCSE::IMessagingInterface::kMessage_DataLoaded:
        recordProbe("data_loaded");
        break;
    case KCSE::IMessagingInterface::kMessage_LoadGame:
        dice::reset();
        recordProbe("load_game");
        break;
    default:
        break;
    }
}
} // namespace

KCSE_EXPORT KCSE::PluginVersionData KCSEPlugin_Version{
#if defined(DICE_ADVISOR_V16)
    KCSE::PluginVersionData::kDataVersion, 16,
#elif defined(DICE_ADVISOR_V15)
    KCSE::PluginVersionData::kDataVersion, 15,
#elif defined(DICE_ADVISOR_V14)
    KCSE::PluginVersionData::kDataVersion, 14,
#elif defined(DICE_ADVISOR_V13)
    KCSE::PluginVersionData::kDataVersion, 13,
#elif defined(DICE_ADVISOR_V12)
    KCSE::PluginVersionData::kDataVersion, 12,
#elif defined(DICE_ADVISOR_V11)
    KCSE::PluginVersionData::kDataVersion, 11,
#elif defined(DICE_ADVISOR_V10)
    KCSE::PluginVersionData::kDataVersion, 10,
#elif defined(DICE_ADVISOR_ACTION_CONTEXT)
    KCSE::PluginVersionData::kDataVersion, 9,
#elif defined(DICE_ADVISOR_TRANSITIONS_V8)
    KCSE::PluginVersionData::kDataVersion, 8,
#elif defined(DICE_ADVISOR_TRANSITIONS_V7)
    KCSE::PluginVersionData::kDataVersion, 7,
#elif defined(DICE_ADVISOR_DIAGNOSTICS_1D_V6)
    KCSE::PluginVersionData::kDataVersion, 6,
#elif defined(DICE_ADVISOR_DIAGNOSTICS_1D)
    KCSE::PluginVersionData::kDataVersion, 5,
#else
    KCSE::PluginVersionData::kDataVersion, 4,
#endif
    "KCD2 Dice Advisor", "KCD2 Dice Advisor contributors",
    {targetVersion}, loaderVersion, KCSE::PluginVersionData::kVersionIndependent_None
};

KCSE_EXPORT bool KCSEPlugin_Load(const KCSE::IKCSEInterface* kcse)
{
    try {
        logDirectory = modulePath(reinterpret_cast<HMODULE>(&__ImageBase)).parent_path();
#ifdef DICE_ADVISOR_V13
        const auto ini = logDirectory / L"kcd2_dice_advisor.ini";
        auto number = [&](const wchar_t* key, int fallback, int low, int high) {
            return std::clamp(static_cast<int>(GetPrivateProfileIntW(L"Advisor", key, fallback, ini.c_str())), low, high);
        };
        wchar_t language[16]{};
#ifdef DICE_ADVISOR_V14
        constexpr auto defaultLanguage = L"en";
#else
        constexpr auto defaultLanguage = L"ru";
#endif
        GetPrivateProfileStringW(L"Advisor", L"Language", defaultLanguage, language, ARRAYSIZE(language), ini.c_str());
        advisorOptions.russian = _wcsicmp(language, L"en") != 0;
        advisorOptions.enabled = number(L"Enabled", 1, 0, 1) != 0;
        advisorOptions.technical = number(L"Technical", 0, 0, 1) != 0;
        advisorOptions.depth = number(L"Depth", 3, 0, 8);
        advisorOptions.x = number(L"X", 24, 0, 3840);
        advisorOptions.y = number(L"Y", 40, 0, 2160);
        advisorOptions.sizePercent = number(L"SizePercent", 200, 75, 350);
#endif
        if (logDirectory.empty() || !recordProbe("load_begin")) {
            return false;
        }
        if (!kcse || kcse->GetKCSEVersion() != loaderVersion ||
            kcse->GetGameVersion() != targetVersion || !targetGame()) {
            recordProbe("unsupported_runtime");
            return false;
        }
        auto* messaging = kcse->GetMessagingInterface();
        tasks = kcse->GetTaskInterface();
        if (!messaging || !tasks ||
            messaging->GetInterfaceVersion() != KCSE::IMessagingInterface::kInterfaceVersion ||
            tasks->GetInterfaceVersion() != KCSE::ITaskInterface::kInterfaceVersion) {
            recordProbe("unsupported_interfaces");
            return false;
        }
        if (dice::autoDicePresent()) {
            recordProbe("dice_hook_skipped_autodice_loaded");
        } else {
            telemetryResolved = dice::resolve(GetModuleHandleW(L"WHGame.dll"));
            if (!telemetryResolved) {
                recordProbe("dice_hook_skipped_unresolved_layout");
            }
        }
        if (!messaging->RegisterListener(onMessage)) {
            recordProbe("listener_registration_failed");
            return false;
        }
        recordProbe("ready");
        return true;
    } catch (...) {
        recordProbe("initialization_failed");
        return false;
    }
}
