module;

#include <common.hxx>
#include <atomic>
#include <stacktrace>

export module common;

export class OverlordFix
{
public:
    class Event
    {
        std::vector<std::pair<int, std::function<void()>>> handlers;

    public:
        // Default priority keeps static init order across modules, so do not rely on it.
        void operator+=(std::function<void()>&& handler) { add(std::move(handler), 100); }

        // Lower runs first, ties keep registration order.
        void add(std::function<void()>&& handler, int priority) { handlers.emplace_back(priority, std::move(handler)); }

        void executeAll() const
        {
            auto ordered = handlers;
            const auto ByPriority = [](const auto& a, const auto& b) { return a.first < b.first; };
            std::stable_sort(ordered.begin(), ordered.end(), ByPriority);
            for (auto& handler : ordered)
                handler.second();
        }
    };

    static Event& onStartupPromptEvent() { static Event e; return e; }
    static Event& onInitEvent() { static Event e; return e; }
    static Event& onIniFileChange() { static Event e; return e; }
    static Event& onShutdownEvent() { static Event e; return e; }
    // gfx_d3d_x86_s.dll handed its import table over; engine functions are callable from here on.
    static Event& onRendererLoadEvent() { static Event e; return e; }
    // Last thing before each Present, on the thread that renders.
    static Event& onPresentEvent() { static Event e; return e; }
    // Ahead of IDirect3DDevice9::Reset, when default pool resources have to go.
    static Event& onDeviceResetEvent() { static Event e; return e; }
    // The renderer has filled vidConfig and not yet handed it to the exe; RendererVidConfig() may be changed.
    static Event& onVidConfigEvent() { static Event e; return e; }
    // After the menus and the console each frame, for 2D text drawn over everything; main thread.
    static Event& onOverlayEvent() { static Event e; return e; }
};

// Set while the F10 panel holds the keyboard, mouse and pad.
export inline std::atomic<bool>& GameInputBlocked()
{
    static std::atomic<bool> bBlocked = false;
    return bBlocked;
}

// Applies a setting now and again on every ini re-read.
export inline void ApplyAndWatch(std::function<void()> fn)
{
    fn();
    OverlordFix::onIniFileChange() += std::function<void()>(std::move(fn));
}

export template<class T = std::filesystem::path>
T GetModulePath(HMODULE hModule)
{
    static constexpr auto INITIAL_BUFFER_SIZE = MAX_PATH;
    static constexpr auto MAX_ITERATIONS = 7;

    if constexpr (std::is_same_v<T, std::filesystem::path>)
    {
        std::u16string ret;
        std::filesystem::path pathret;
        auto bufferSize = INITIAL_BUFFER_SIZE;
        for (size_t iterations = 0; iterations < MAX_ITERATIONS; ++iterations)
        {
            ret.resize(bufferSize);
            auto charsReturned = GetModuleFileNameW(hModule, (LPWSTR)&ret[0], bufferSize);
            if (charsReturned < ret.length())
            {
                ret.resize(charsReturned);
                pathret = ret;
                return pathret;
            }
            bufferSize *= 2;
        }
    }
    else
    {
        T ret;
        auto bufferSize = INITIAL_BUFFER_SIZE;
        for (size_t iterations = 0; iterations < MAX_ITERATIONS; ++iterations)
        {
            ret.resize(bufferSize);
            size_t charsReturned = 0;
            if constexpr (std::is_same_v<T, std::string>)
                charsReturned = GetModuleFileNameA(hModule, &ret[0], bufferSize);
            else
                charsReturned = GetModuleFileNameW(hModule, &ret[0], bufferSize);
            if (charsReturned < ret.length())
            {
                ret.resize(charsReturned);
                return ret;
            }
            bufferSize *= 2;
        }
    }
    return T();
}

export template<class T = std::filesystem::path>
T GetThisModulePath()
{
    HMODULE hm = NULL;
    constexpr DWORD nFlags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    GetModuleHandleExW(nFlags, (LPCWSTR)&OverlordFix::onInitEvent, &hm);
    T r = GetModulePath<T>(hm);
    if constexpr (std::is_same_v<T, std::filesystem::path>)
        return r.parent_path();
    else if constexpr (std::is_same_v<T, std::string>)
        return r.substr(0, r.find_last_of("/\\") + 1);
    else
        return r.substr(0, r.find_last_of(L"/\\") + 1);
}

export template<class T = std::filesystem::path>
T GetExeModulePath()
{
    T r = GetModulePath<T>(NULL);
    if constexpr (std::is_same_v<T, std::filesystem::path>)
        return r.parent_path();
    else if constexpr (std::is_same_v<T, std::string>)
        return r.substr(0, r.find_last_of("/\\") + 1);
    else
        return r.substr(0, r.find_last_of(L"/\\") + 1);
}

export template<class T = std::filesystem::path>
T GetExeModuleName()
{
    const T moduleFileName = GetModulePath<T>(NULL);
    if constexpr (std::is_same_v<T, std::filesystem::path>)
        return moduleFileName.filename();
    else if constexpr (std::is_same_v<T, std::string>)
        return moduleFileName.substr(moduleFileName.find_last_of("/\\") + 1);
    else
        return moduleFileName.substr(moduleFileName.find_last_of(L"/\\") + 1);
}

export inline bool IsForeground()
{
    DWORD nProcess = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &nProcess);
    return nProcess == GetCurrentProcessId();
}

// Walks the call stack for Ultimate ASI Loader, so one binary works as a UAL plugin or on its own.
export bool IsUALPresent()
{
    for (const auto& entry : std::stacktrace::current())
    {
        constexpr DWORD nFlags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
        HMODULE hModule = NULL;
        if (GetModuleHandleExA(nFlags, (LPCSTR)entry.native_handle(), &hModule) &&
            GetProcAddress(hModule, "IsUltimateASILoader"))
            return true;
    }
    return false;
}

export class CallbackHandler
{
public:
    // Runs now if the dll is loaded, and on every later load: vid_restart unloads the renderer and loads it again.
    static inline void RegisterCallback(std::wstring_view module_name, std::function<void()>&& fn)
    {
        if (module_name.empty() || GetModuleHandleW(module_name.data()) != NULL)
            fn();

        if (module_name.empty())
            return;

        RegisterDllNotification();
        GetOnModuleLoadCallbackList().emplace(module_name, std::move(fn));
    }

private:
    struct Comparator
    {
        bool operator()(const std::wstring& s1, const std::wstring& s2) const
        {
            return _wcsicmp(s1.c_str(), s2.c_str()) < 0;
        }
    };

    // Several modules wait on the same dll.
    static inline std::multimap<std::wstring, std::function<void()>, Comparator>& GetOnModuleLoadCallbackList()
    {
        static std::multimap<std::wstring, std::function<void()>, Comparator> onModuleLoad;
        return onModuleLoad;
    }

    static inline void invokeOnModuleLoad(std::wstring_view module_name)
    {
        const auto range = GetOnModuleLoadCallbackList().equal_range(module_name.data());
        for (auto it = range.first; it != range.second; ++it)
            it->second();
    }

    typedef NTSTATUS(NTAPI* _LdrRegisterDllNotification)(ULONG, PVOID, PVOID, PVOID);

    struct LDR_DLL_LOADED_NOTIFICATION_DATA
    {
        ULONG Flags;
        PUNICODE_STRING FullDllName;
        PUNICODE_STRING BaseDllName;
        PVOID DllBase;
        ULONG SizeOfImage;
    };

    static inline void CALLBACK LdrDllNotification(ULONG NotificationReason,
        LDR_DLL_LOADED_NOTIFICATION_DATA* NotificationData, PVOID)
    {
        static constexpr auto LDR_DLL_NOTIFICATION_REASON_LOADED = 1;
        if (NotificationReason == LDR_DLL_NOTIFICATION_REASON_LOADED)
            invokeOnModuleLoad(NotificationData->BaseDllName->Buffer);
    }

    static inline void RegisterDllNotification()
    {
        static void* cookie = nullptr;
        const auto pRegister = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification");
        const auto LdrRegisterDllNotification = (_LdrRegisterDllNotification)pRegister;
        if (LdrRegisterDllNotification && !cookie)
            LdrRegisterDllNotification(0, LdrDllNotification, 0, &cookie);
    }
};
