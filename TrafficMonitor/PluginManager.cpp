#include "stdafx.h"
#include <Windows.h>
#include <cstddef>
#include <functional>
#include <unordered_map>
#include <locale>
#include <initializer_list>
#include <string.h>
#include "DrawTextManager.h"
#include "PluginManager.h"
#include "Common.h"
#include "TrafficMonitor.h"
#include "FilePathHelper.h"
#include "IniHelper.h"

#define PLUGIN_UNSUPPORT_VERSION 0      //不被支持的插件版本

CPluginManager::CPluginManager()
{
}

CPluginManager::~CPluginManager()
{
    //卸载插件
    for (const auto& m : m_modules)
        FreeLibrary(m.plugin_module);
}

static wstring WcharArrayToWString(const wchar_t* str)
{
    if (str == nullptr)
        return wstring();
    else
        return wstring(str);
}

/////////////////////////////////////////////////////////////////////////////////////
// 插件崩溃保护
// 加载插件前在plugin_guard.ini中记录正在加载的插件，加载完成后清除；程序崩溃时，如果崩溃地址位于某个插件模块中，
// 也会记录下来。下次启动时自动禁用这些插件，防止一个有问题的插件导致程序每次启动都崩溃。
// 使用UTF-16编码的ini文件和Get/WritePrivateProfileStringW，以便在崩溃处理函数中也能安全地写入。

static std::wstring g_plugin_guard_path;
static wchar_t g_plugin_guard_path_buff[MAX_PATH * 2]{};    //崩溃处理函数中使用，避免在崩溃时分配内存

//已加载的插件模块及其文件名。崩溃处理函数中只读取这个固定大小的表，不分配内存
struct LoadedPluginEntry
{
    HMODULE hModule;
    wchar_t file_name[MAX_PATH];
};
static const int MAX_GUARDED_PLUGINS = 64;
static LoadedPluginEntry g_loaded_plugins[MAX_GUARDED_PLUGINS]{};
static volatile LONG g_loaded_plugin_count = 0;

static void RegisterLoadedPlugin(HMODULE hModule, const std::wstring& file_name)
{
    LONG index = g_loaded_plugin_count;
    if (hModule == NULL || index >= MAX_GUARDED_PLUGINS)
        return;
    g_loaded_plugins[index].hModule = hModule;
    wcsncpy_s(g_loaded_plugins[index].file_name, file_name.c_str(), _TRUNCATE);
    InterlockedIncrement(&g_loaded_plugin_count);
}

static void InitPluginGuardFile()
{
    g_plugin_guard_path = theApp.m_config_dir + L"plugin_guard.ini";
    wcsncpy_s(g_plugin_guard_path_buff, g_plugin_guard_path.c_str(), _TRUNCATE);
    if (!CCommon::FileExist(g_plugin_guard_path.c_str()))
    {
        HANDLE hFile = CreateFileW(g_plugin_guard_path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hFile != INVALID_HANDLE_VALUE)
        {
            const unsigned char bom[2]{ 0xFF, 0xFE };   //UTF-16 LE BOM
            DWORD written{};
            WriteFile(hFile, bom, 2, &written, NULL);
            CloseHandle(hFile);
        }
    }
}

static void WritePluginGuardValue(const wchar_t* key, const wchar_t* value)
{
    if (!g_plugin_guard_path.empty())
        WritePrivateProfileStringW(L"plugin_guard", key, value, g_plugin_guard_path.c_str());
}

static std::wstring ReadPluginGuardValue(const wchar_t* key)
{
    if (g_plugin_guard_path.empty())
        return std::wstring();
    wchar_t buff[MAX_PATH]{};
    GetPrivateProfileStringW(L"plugin_guard", key, L"", buff, MAX_PATH, g_plugin_guard_path.c_str());
    return buff;
}

void CPluginManager::RecordCrash(void* exception_address)
{
    //此函数在未处理异常过滤函数中调用，此时堆可能已经损坏，因此不能分配内存
    if (exception_address == nullptr || g_plugin_guard_path_buff[0] == L'\0')
        return;
    HMODULE hCrashModule{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        static_cast<LPCWSTR>(exception_address), &hCrashModule))
        return;
    LONG count = g_loaded_plugin_count;
    for (LONG i = 0; i < count && i < MAX_GUARDED_PLUGINS; i++)
    {
        if (g_loaded_plugins[i].hModule == hCrashModule)
        {
            WritePrivateProfileStringW(L"plugin_guard", L"crashed", g_loaded_plugins[i].file_name, g_plugin_guard_path_buff);
            break;
        }
    }
}

bool CPluginManager::DisableCrashedPlugins()
{
    InitPluginGuardFile();
    std::set<std::wstring> crashed_plugins;
    std::wstring loading = ReadPluginGuardValue(L"loading");
    std::wstring suspect = ReadPluginGuardValue(L"suspect");
    std::wstring crashed = ReadPluginGuardValue(L"crashed");
    //崩溃发生在插件模块中：直接禁用
    if (!crashed.empty())
        crashed_plugins.insert(crashed);
    //上次加载某个插件时程序退出了（可能是崩溃，也可能是断电或被结束进程）。
    //为了避免误伤，连续两次在加载同一个插件时退出才禁用它
    if (!loading.empty())
    {
        if (_wcsicmp(loading.c_str(), suspect.c_str()) == 0)
        {
            crashed_plugins.insert(loading);
            WritePluginGuardValue(L"suspect", nullptr);
        }
        else
        {
            WritePluginGuardValue(L"suspect", loading.c_str());
        }
    }
    WritePluginGuardValue(L"loading", nullptr);
    WritePluginGuardValue(L"crashed", nullptr);

    bool disabled_any{};
    for (const auto& file_name : crashed_plugins)
    {
        if (!theApp.m_cfg_data.plugin_disabled.Contains(file_name))
        {
            theApp.m_cfg_data.plugin_disabled.SetStrContained(file_name, true);
            theApp.AddUserNotice(CCommon::LoadText(IDS_TRAFFICMONITOR_PLUGIN_NITIFICATION).GetString(),
                CCommon::LoadTextFormat(IDS_PLUGIN_DISABLED_AFTER_CRASH, { file_name }).GetString());
            disabled_any = true;
        }
    }
    if (disabled_any)
    {
        //只写入插件禁用设置（此时其他设置还没有载入，不能调用SaveConfig）
        CIniHelper ini{ theApp.m_config_path };
        ini.WriteString(L"config", L"plugin_disabled", theApp.m_cfg_data.plugin_disabled.ToString());
        ini.Save();
    }
    return disabled_any;
}

//在SEH保护下载入插件dll并获取插件对象。插件的DllMain或TMPluginGetInstance中发生异常时返回false
static bool LoadLibrarySafe(const wchar_t* path, HMODULE& hModule, DWORD& error_code)
{
    __try
    {
        hModule = LoadLibraryW(path);
        if (hModule == NULL)
            error_code = GetLastError();
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

static bool GetPluginInstanceSafe(pfTMPluginGetInstance func, ITMPlugin*& plugin)
{
    __try
    {
        plugin = func();
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        plugin = nullptr;
        return false;
    }
}

void CPluginManager::LoadPlugins()
{
    //上次运行时在加载插件时崩溃，或者崩溃发生在插件中，则禁用对应的插件
    DisableCrashedPlugins();

    //从plugins目录下加载插件
    wstring plugin_dir;
    plugin_dir = CCommon::GetModuleDir() + L"plugins";
    vector<wstring> plugin_files;
    CCommon::GetFiles((plugin_dir + L"\\*.dll").c_str(), plugin_files);		//获取Plugins目录下所有的dll文件的文件名
    for (const auto& file : plugin_files)
    {
        //插件信息
        m_modules.push_back(PluginInfo());
        PluginInfo& plugin_info{ m_modules.back() };
        //插件dll的路径
        plugin_info.file_path = plugin_dir + file;
        //插件文件名
        std::wstring file_name{ file };
        if (!file_name.empty() && (file_name[0] == L'\\' || file_name[0] == L'/'))
            file_name = file_name.substr(1);
        //如果插件被禁用，则不加载插件
        if (theApp.m_cfg_data.plugin_disabled.Contains(file_name))
        {
            plugin_info.state = PluginState::PS_DISABLE;
            continue;
        }
        //记录正在加载的插件。如果加载过程中程序崩溃，下次启动时会自动禁用这个插件
        WritePluginGuardValue(L"loading", file_name.c_str());
        //载入dll
        DWORD load_error{};
        if (!LoadLibrarySafe(plugin_info.file_path.c_str(), plugin_info.plugin_module, load_error))
        {
            //DllMain中发生了异常
            plugin_info.plugin_module = NULL;
            plugin_info.state = PluginState::PS_MUDULE_LOAD_FAILED;
            plugin_info.error_code = ERROR_DLL_INIT_FAILED;
            WritePluginGuardValue(L"loading", nullptr);
            continue;
        }
        if (plugin_info.plugin_module == NULL)
        {
            plugin_info.state = PluginState::PS_MUDULE_LOAD_FAILED;
            plugin_info.error_code = load_error;
            WritePluginGuardValue(L"loading", nullptr);
            continue;
        }
        RegisterLoadedPlugin(plugin_info.plugin_module, file_name);
        // hook插件导入的User32.dll下的DrawText系列函数
        ReplacePluginDrawTextFunction(plugin_info.plugin_module);
        //获取函数的入口地址
        pfTMPluginGetInstance TMPluginGetInstance = (pfTMPluginGetInstance)::GetProcAddress(plugin_info.plugin_module, "TMPluginGetInstance");
        if (TMPluginGetInstance == NULL)
        {
            plugin_info.state = PluginState::PS_FUNCTION_GET_FAILED;
            plugin_info.error_code = GetLastError();
            WritePluginGuardValue(L"loading", nullptr);
            continue;
        }
        //创建插件对象
        if (!GetPluginInstanceSafe(TMPluginGetInstance, plugin_info.plugin))
        {
            plugin_info.state = PluginState::PS_FUNCTION_GET_FAILED;
            plugin_info.error_code = ERROR_DLL_INIT_FAILED;
            WritePluginGuardValue(L"loading", nullptr);
            continue;
        }
        if (plugin_info.plugin == nullptr)
        {
            WritePluginGuardValue(L"loading", nullptr);
            continue;
        }
        //检查插件版本
        int version = plugin_info.plugin->GetAPIVersion();
        if (version <= PLUGIN_UNSUPPORT_VERSION)
        {
            plugin_info.state = PluginState::PS_VERSION_NOT_SUPPORT;
            WritePluginGuardValue(L"loading", nullptr);
            continue;
        }

        //调用初始化函数
        if (version >= 7)
        {
            plugin_info.plugin->OnInitialize(&theApp);
        }

        //向插件传递配置文件的路径
        std::wstring config_dir = theApp.m_config_dir;
        config_dir += L"plugins\\";
        if (version >= 2)
        {
            CreateDirectory(config_dir.c_str(), NULL);       //如果plugins不存在，则创建它
            plugin_info.plugin->OnExtenedInfo(ITMPlugin::EI_CONFIG_DIR, config_dir.c_str());
        }

        //获取插件信息
        for (int i{}; i < ITMPlugin::TMI_MAX; i++)
        {
            ITMPlugin::PluginInfoIndex index{ static_cast<ITMPlugin::PluginInfoIndex>(i) };
            plugin_info.properties[index] = WcharArrayToWString(plugin_info.plugin->GetInfo(index));
        }

        //获取插件显示项目
        int index = 0;
        while (true)
        {
            IPluginItem* item = plugin_info.plugin->GetItem(index);
            if (item == nullptr)
                break;
            plugin_info.plugin_items.push_back(item);
            m_plugins.push_back(item);
            m_plguin_item_map[item] = plugin_info.plugin;
            index++;
        }
        //插件加载完成
        WritePluginGuardValue(L"loading", nullptr);
        if (_wcsicmp(ReadPluginGuardValue(L"suspect").c_str(), file_name.c_str()) == 0)
            WritePluginGuardValue(L"suspect", nullptr);
    }
    // hook MFC导入的User32.dll下的DrawText系列函数
    ReplaceMfcDrawTextFunction();

    //初始化所有任务栏显示项目
    for (const auto& display_item : AllDisplayItems)
    {
        m_all_display_items_with_plugins.insert(display_item);
    }
    for (const auto& display_item : m_plugins)
    {
        m_all_display_items_with_plugins.insert(display_item);
    }
}

const std::vector<IPluginItem*>& CPluginManager::GetPluginItems() const
{
    return m_plugins;
}

const std::vector<CPluginManager::PluginInfo>& CPluginManager::GetPlugins() const
{
    return m_modules;
}

IPluginItem* CPluginManager::GetItemById(const std::wstring& item_id)
{
    for (const auto& item : m_plugins)
    {
        if (item->GetItemId() == item_id)
            return item;
    }
    return nullptr;
}

IPluginItem* CPluginManager::GetItemByIndex(int index)
{
    if (index >= 0 && index < static_cast<int>(m_plugins.size()))
        return m_plugins[index];
    return nullptr;
}

int CPluginManager::GetItemIndex(IPluginItem* item) const
{
    for (auto iter = m_plugins.begin(); iter != m_plugins.end(); ++iter)
    {
        if (*iter == item)
            return iter - m_plugins.begin();
    }
    return -1;
}

ITMPlugin* CPluginManager::GetPluginByItem(IPluginItem* pItem)
{
    if (pItem == nullptr)
        return nullptr;
    return m_plguin_item_map[pItem];
}

int CPluginManager::GetPluginIndex(ITMPlugin* plugin) const
{
    for (auto iter = m_modules.begin(); iter != m_modules.end(); ++iter)
    {
        if (iter->plugin == plugin)
            return iter - m_modules.begin();
    }
    return -1;
}

void CPluginManager::EnumPlugin(std::function<void(ITMPlugin*)> func) const
{
    for (const auto& item : m_modules)
    {
        if (item.plugin != nullptr)
        {
            func(item.plugin);
        }
    }
}

void CPluginManager::EnumPluginItem(std::function<void(IPluginItem*)> func) const
{
    for (const auto& item : m_plugins)
    {
        if (item != nullptr)
        {
            func(item);
        }
    }
}

const std::set<CommonDisplayItem>& CPluginManager::AllDisplayItemsWithPlugins()
{
    return m_all_display_items_with_plugins;
}


int CPluginManager::GetItemWidth(IPluginItem* pItem, CDC* pDC)
{
    int width = 0;
    ITMPlugin* plugin = GetPluginByItem(pItem);
    if (plugin != nullptr && plugin->GetAPIVersion() >= 3)
    {
        width = pItem->GetItemWidthEx(pDC->GetSafeHdc());       //优先使用GetItemWidthEx接口获取宽度
    }
    if (width == 0)
    {
        width = theApp.DPI(pItem->GetItemWidth());
    }
    return width;
}

std::wstring CPluginManager::PluginInfo::Property(ITMPlugin::PluginInfoIndex index) const
{
    auto iter = properties.find(index);
    if (iter != properties.end())
        return iter->second;
    return wstring();
}

template <class T>
void inline CopyData(void* from, T* to)
{
    ::memcpy(to, from, sizeof(T));
}

auto inline GetCLocale() noexcept
    -> const std::locale&
{
    const static std::locale restlt{"C"};
    return restlt;
};

/**
 * @brief 将输入的dll名称转大写
 *
 * @param dll_name 输入的dll名称
 * @param expected_length 期望的dll名称长度，不匹配则无操作
 * @return std::string 大写的dll名称
 */
std::string UpperDllName(const char* dll_name, std::size_t expected_length)
{
    std::string result{};
    result.resize(expected_length);
    const char* dll_name_last = &dll_name[expected_length];
    std::transform(dll_name, dll_name_last, result.begin(),
                   [](char c) -> char
                   { return std::toupper(c, GetCLocale()); });
    return result;
}

std::string UpperDllName(const char* dll_name)
{
    std::string result{};
    for (std::size_t i = 0; i < 256; ++i)
    {
        auto current_char = dll_name[i];
        if (current_char == '\0')
        {
            result += '\0';
            break;
        }
        result += std::toupper(current_char, GetCLocale());
    }
    return result;
}

class DllName
{
public:
    class FunctionNameImpl
    {
        using Handler = std::function<void(void**, void*)>;
        friend DllName;

    public:
        /**
         * @brief Construct a new Function Name Impl object
         *
         * @param function_name 函数名称
         * @param on_function_find_handler 当查找到函数时执行的方法，
         类型为std::function<void(void** pp_found_function_address, void* p_args)>
         */
        FunctionNameImpl(const std::string& function_name, Handler on_function_find_handler)
            : m_function_name{function_name}, m_on_function_find_handler{on_function_find_handler}, m_p_function{}
        {
        }
        ~FunctionNameImpl() = default;

        void OnFunctionFind(void** pp_found_fuction, void* p_args) const
        {
            m_on_function_find_handler(pp_found_fuction, p_args);
        }

        auto NameString() const noexcept
            -> const std::string&
        {
            return m_function_name;
        }

    private:
        void* m_p_function;
        Handler m_on_function_find_handler;
        std::string m_function_name;
    };
    using FunctionName = FunctionNameImpl;

private:
    std::unordered_map<void*, FunctionName> m_function_name_map{};
    std::string m_dll_name;

public:
    DllName(const char* dll_name, std::size_t expected_length, std::initializer_list<FunctionName> function_names_in_dll)
        : m_dll_name{UpperDllName(dll_name, expected_length)}
    {
        auto h_dll = ::LoadLibraryA(dll_name);
        if (h_dll)
        {
            for (auto function_name : function_names_in_dll)
            {
                auto* function_pointer =
                    reinterpret_cast<void*>(::GetProcAddress(h_dll, function_name.NameString().c_str()));

                auto exist_it = m_function_name_map.find(function_pointer);
                if (exist_it == m_function_name_map.end())
                {
                    m_function_name_map.emplace(std::move(std::make_pair(function_pointer, function_name)));
                }
            }
            ::FreeLibrary(h_dll);
        }
    }
    ~DllName() = default;

    auto NameString() const noexcept
        -> const std::string&
    {
        return m_dll_name;
    }

    auto MatchFunctionPointer(void* found_pointer) const noexcept
        -> const FunctionName*
    {
        auto it = m_function_name_map.find(found_pointer);
        if (it != m_function_name_map.end())
        {
            return &it->second;
        }
        return nullptr;
    }
};

using FunctionName = DllName::FunctionNameImpl;

class DllMap
{
private:
    std::unordered_map<std::string, DllName> m_dll_name_map;

public:
    DllMap(std::initializer_list<DllName> dll_names)
    {
        for (auto&& dll_name : dll_names)
        {
            auto exist_dll_name = m_dll_name_map.find(dll_name.NameString());
            if (exist_dll_name == m_dll_name_map.end())
            {
                m_dll_name_map.emplace(std::make_pair(dll_name.NameString(), dll_name));
            }
        }
    }
    ~DllMap() = default;

    auto MatchDllName(const char* any_case_string) const
        -> const DllName*
    {
        std::string capital_dll_name = UpperDllName(any_case_string);
        auto it = m_dll_name_map.find(capital_dll_name);
        if (it != m_dll_name_map.end())
        {
            return &it->second;
        }
        return nullptr;
    }
};

#define ARR_ARRLENGTH(c_array) c_array, GetArrayLength(c_array)

void CPluginManager::ReplacePluginDrawTextFunction(HMODULE plgin_dll_module) noexcept
{
    auto* p_plugin_dll_module = reinterpret_cast<BYTE*>(plgin_dll_module);

    auto p_dos_header = reinterpret_cast<PIMAGE_DOS_HEADER>(plgin_dll_module);

    auto p_image_nt_headers = reinterpret_cast<PIMAGE_NT_HEADERS>(
        p_plugin_dll_module + p_dos_header->e_lfanew);

    auto p_optional_header = reinterpret_cast<PIMAGE_OPTIONAL_HEADER>(
        &p_image_nt_headers->OptionalHeader);

    auto import_table_offset =
        p_optional_header->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    auto p_current_import_desc = reinterpret_cast<PIMAGE_IMPORT_DESCRIPTOR>(
        p_plugin_dll_module + import_table_offset);

    //不区分大小写，需要输入的dll中导入表里User32.dll的4个函数
    static const char user32_dll_name[] = "User32.dll";
    static const DllName dll_names{ARR_ARRLENGTH(user32_dll_name),
                                   {{"DrawTextA", User32DrawTextManager::A::GetReplaceOperation()},
                                    {"DrawTextW", User32DrawTextManager::W::GetReplaceOperation()},
                                    {"DrawTextExA", User32DrawTextManager::ExA::GetReplaceOperation()},
                                    {"DrawTextExW", User32DrawTextManager::ExW::GetReplaceOperation()}}};
    static const DllMap dll_map{{dll_names}};

    while (p_current_import_desc->FirstThunk != NULL)
    {
        const auto* p_import_dll_name = reinterpret_cast<char*>(
            p_plugin_dll_module + p_current_import_desc->Name);

        auto* p_matched_dll_name = dll_map.MatchDllName(p_import_dll_name);
        if (p_matched_dll_name != nullptr)
        {
            //搜索IAT表
            auto p_current_chunk = reinterpret_cast<PIMAGE_THUNK_DATA>(
                p_plugin_dll_module + p_current_import_desc->FirstThunk);

            while (p_current_chunk->u1.AddressOfData != NULL)
            {
                static_assert(sizeof(p_current_chunk->u1.Function) == sizeof(void*), "Length not match!");
                auto p_target_pointer = reinterpret_cast<void**>(&p_current_chunk->u1.Function);

                auto p_matched_function =
                    p_matched_dll_name->MatchFunctionPointer(*p_target_pointer);
                if (p_matched_function != nullptr)
                {
                    p_matched_function->OnFunctionFind(p_target_pointer, nullptr);
                }
                ++p_current_chunk;
            }
        }
        ++p_current_import_desc;
    }
}

void CPluginManager::ReplaceMfcDrawTextFunction() noexcept
{
    HMODULE mfc_module = ::LoadLibraryA("mfc140u.dll");
    if (mfc_module != NULL)
    {
        ReplacePluginDrawTextFunction(mfc_module);
        ::FreeLibrary(mfc_module);
    }
}
