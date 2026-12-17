module;

#include <common.hxx>
#include <DbgHelp.h>
#include <format>

#pragma comment(lib, "dbghelp.lib")

export module crashdump;

import common;
import logging;

// Same file name as Ultimate ASI Loader's, both write to this folder.
static std::filesystem::path DumpPath()
{
    const auto folder = GetExeModulePath<std::filesystem::path>() / "CrashDumps";
    std::error_code ec;
    std::filesystem::create_directory(folder, ec);

    SYSTEMTIME now{};
    GetLocalTime(&now);
    return folder / std::format("{}.{:04}{:02}{:02}{:02}{:02}{:02}.dmp", GetExeModuleName<std::string>(),
        now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
}

static bool WriteDump(const std::filesystem::path& path, EXCEPTION_POINTERS* pInfo)
{
    const auto hFile = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
        return false;

    constexpr auto nType = static_cast<MINIDUMP_TYPE>(MiniDumpWithDataSegs | MiniDumpWithHandleData
        | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules | MiniDumpWithIndirectlyReferencedMemory);
    MINIDUMP_EXCEPTION_INFORMATION info{ GetCurrentThreadId(), pInfo, FALSE };
    const auto bWritten = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), hFile, nType, &info, nullptr, nullptr);

    CloseHandle(hFile);
    return bWritten != FALSE;
}

static LONG WINAPI OnCrash(EXCEPTION_POINTERS* pInfo)
{
    const auto path = DumpPath();
    const auto bWritten = WriteDump(path, pInfo);

    LogWarn("CrashDump: exception 0x{:08X} at 0x{:08X}, {} CrashDumps\\{}", pInfo->ExceptionRecord->ExceptionCode,
        reinterpret_cast<uintptr_t>(pInfo->ExceptionRecord->ExceptionAddress),
        bWritten ? "dump written to" : "could not write", path.filename().string());
    return EXCEPTION_CONTINUE_SEARCH;
}

class CrashDump
{
public:
    CrashDump()
    {
        // Does nothing when the folder exists at launch, Ultimate ASI Loader writes the dump then.
        OverlordFix::onInitEvent() += []() { SetUnhandledExceptionFilter(OnCrash); };
    }
} CrashDump;
