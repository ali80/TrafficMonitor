
// TrafficMonitor.h : PROJECT_NAME 应用程序的主头文件
//

#pragma once

#ifndef __AFXWIN_H__
#error "在包含此文件之前包含“stdafx.h”以生成 PCH 文件"
#endif

#include "resource.h"       // 主符号
#include "Common.h"
#include "WinVersionHelper.h"
#include "SimpleXML.h"
#include "TaskbarDefaultStyle.h"
#include <map>
#include "OpenHardwareMonitor/OpenHardwareMonitorApi.h"
#include "PluginManager.h"
#include "Nullable.hpp"
#include "TaskBarDlgDrawCommon.h"
#include "DllFunctions.h"
#include "StrTable.h"
#include "PluginUpdateHelper.h"
#include "PluginInterface.h"
#include "AppUpdater.h"
#include <atomic>

// CTrafficMonitorApp:
// 有关此类的实现，请参阅 TrafficMonitor.cpp
//


class CTrafficMonitorApp : public CWinApp, public ITrafficMonitor
{
public:
    //各种路径
    static CTrafficMonitorApp* self;
    wstring m_module_dir;       //程序exe文件的目录
    wstring m_appdata_dir;
    wstring m_module_path;      //程序exe文件的路径
    wstring m_module_path_reg;  //用于作为写入注册表开机自项的exe文件的路径（如果路径中有空格，加上引号）
    wstring m_config_path;
    wstring m_history_traffic_path;
    wstring m_log_path;
    wstring m_skin_path;
    wstring m_system_dir;
    wstring m_config_dir;

    //以下数据定义为App类中的公共成员，以便于在主对话框和任务栏窗口中都能访问
    std::atomic<unsigned __int64> m_in_speed{};      //下载速度
    std::atomic<unsigned __int64> m_out_speed{};     //上传速度
    int m_cpu_usage{ -1 };      //CPU利用率
    int m_memory_usage{ -1 };   //内存利用率
    int m_used_memory{};    //可用物理内存（单位为KB）
    int m_total_memory{};   //物理内存总量（单位为KB）
    float m_cpu_temperature{ -1 };  //CPU温度
    float m_cpu_freq{ -1 };  //CPU 频率
    float m_gpu_temperature{ -1 };  //显卡温度
    float m_hdd_temperature{ -1 };  //硬盘温度
    float m_main_board_temperature{ -1 };    //主板温度
    int m_gpu_usage{ -1 };      //显卡利用率
    int m_hdd_usage{ -1 };      //硬盘利用率

    std::atomic<unsigned __int64> m_today_up_traffic{};  //今天已使用的上传流量
    std::atomic<unsigned __int64> m_today_down_traffic{};    //今天已使用的下载流量

    bool m_cannot_save_config_warning{ true };  //指示是否会在无法保存设置时弹出提示框
    bool m_cannot_save_global_config_warning{ true };   //指示是否会在无法保存设置时弹出提示框

    bool m_module_dir_writable{ true };         //指示程序所在目录是否可写

    //选项设置数据
    MainWndSettingData m_main_wnd_data;
    TaskBarSettingData m_taskbar_data;
    GeneralSettingData m_general_data;
    //其他设置数据
    MainConfigData m_cfg_data;
    int m_notify_interval;      //弹出通知消息的时间间隔
    bool m_debug_log{};
    bool m_taksbar_transparent_color_enable{};
    bool m_last_light_mode{};
    bool m_show_mouse_panetrate_tip{};  //是否显示开启“鼠标穿透”时的提示消息。
    bool m_show_dot_net_notinstalled_tip{};
    bool m_show_pawnio_not_installed_tip{};    //是否提示未安装PawnIO驱动

    //bool m_is_windows10_fall_creator;
    CWinVersionHelper m_win_version;        //当前Windows的版本

    HICON m_notify_icons[MAX_NOTIFY_ICON];

    CTaskbarDefaultStyle m_taskbar_default_style;
    CPluginManager m_plugins;
    CDllFunctions m_dll_functions;
    CStrTable m_str_table;
    CPluginUpdateHelper m_plugin_update;

    CMenu m_main_menu;          //主窗口右键菜单
    CMenu m_main_menu_plugin;   //右击主窗口插件区域的右键菜单
    CMenu m_main_menu_plugin_sub_menu;
    CMenu m_taskbar_menu;       //任务栏窗口右键菜单
    CMenu m_taskbar_menu_plugin;    //右击任务栏窗口插件区域的右键菜单
    CMenu m_taskbar_menu_plugin_sub_menu;

#ifndef WITHOUT_TEMPERATURE
    //OpenHardwareMonitor 接口的指针
    std::shared_ptr<OpenHardwareMonitorApi::IOpenHardwareMonitor> m_pMonitor{};
#endif // !WITHOUT_TEMPERATURE

    CCriticalSection m_minitor_lib_critical;        //用于访问OpenHardwareMonitor进行线程同步的临界区对象
    std::atomic<bool> m_hardware_items_changed{};   //the monitor thread has to apply m_general_data.hardware_monitor_item
    //CCriticalSection m_lftable_critical;            //用于访问LfTable2进行线程同步的临界区对象
    CLazyConstructable<class CTaskBarDlgDrawCommonSupport> m_d2d_taskbar_draw_common_support{}; // 当使用D2D渲染时自动初始化的全局依赖

public:
    CTrafficMonitorApp();

    void LoadLanguageConfig();
    void LoadConfig();
    void SaveConfig();
    void LoadPluginDisabledSettings();

    void LoadGlobalConfig();
    void SaveGlobalConfig();

    int DPI(int pixel);
    void DPI(CRect& rect);
    void DPIFromWindow(CWnd* pWnd);
    int GetDpi() const { return m_dpi; }
    void SetDPI(int dpi) { m_dpi = dpi; }

    //检查更新的结果（作为WM_UPDATE_CHECK_DONE消息的lParam）
    enum UpdateCheckResult
    {
        UCR_FAILED,         //检查失败
        UCR_UP_TO_DATE,     //已是最新版本
        UCR_AVAILABLE,      //有新版本
        UCR_SKIPPED,        //有新版本，但用户选择了跳过这个版本
    };

    //检查更新（在后台线程中调用），完成后向主窗口发送WM_UPDATE_CHECK_DONE消息。manual为true表示用户手动检查
    void CheckUpdate(bool manual);
    void CheckUpdateInThread(bool manual); //在后台线程中检查更新
    //检查更新线程函数
    static UINT CheckUpdateThreadFunc(LPVOID lpParam);

    //获取最近一次检查更新得到的信息
    CAppUpdater::UpdateInfo GetLatestUpdateInfo(std::wstring* error = nullptr);
    //在后台线程中下载并安装指定的更新，完成后向主窗口发送WM_UPDATE_INSTALL_DONE消息
    void InstallUpdateInThread(const CAppUpdater::UpdateInfo& info);
    bool IsInstallingUpdate() const { return m_installing_update; }
    //获取最近一次安装更新失败的原因
    std::wstring GetUpdateInstallError();

    //用户选择跳过的版本（检查更新的线程也会读取，需要加锁）
    std::wstring GetSkipUpdateVersion();
    void SetSkipUpdateVersion(const std::wstring& version);
    static UINT InitOpenHardwareMonitorLibThreadFunc(LPVOID lpParam);

    bool SetAutoRun(bool auto_run, bool task_scheduler);
    bool GetAutoRun(wstring* auto_run_path, bool task_scheduler);        //判断是否开机自动进行，如果是，将开机自动运行的路径写入auto_run_path

    bool SetAutoRunByRegistry(bool auto_run);       //通过注册表实现开机自启动
    bool SetAutoRunByTaskScheduler(bool auto_run);  //通过任务计划实现开机自启动
    void DeleteAutoRunRegistryValueQuietly();       //删除注册表中的开机自启动项（不弹出任何提示）

    //启动时检查并修复开机自启动设置（exe被移动/更新后路径失效、旧版任务定义、需要管理员权限的程序无法通过注册表自启动等）
    void RepairAutoRun();

    //添加一条需要通知用户的消息（线程安全）。消息会写入日志，并由主窗口以通知区气泡的方式显示，不会弹出模态对话框
    //url不为空时，点击通知会打开这个网址
    struct UserNotice
    {
        std::wstring title;
        std::wstring message;
        std::wstring url;
    };
    void AddUserNotice(const std::wstring& title, const std::wstring& message, const std::wstring& url = std::wstring());
    //取出一条待显示的通知消息，没有消息时返回false
    bool PopUserNotice(UserNotice& notice);
    //把一条未能显示的通知放回队列的开头
    void RequeueUserNotice(const UserNotice& notice);

    //重新启动程序。新进程会等待当前进程退出后再启动
    void RestartApplication(const std::wstring& extra_args = std::wstring());

    //获取系统信息文本
    CString GetSystemInfoString();

    void InitMenuResourse();

    //获取一个图标资源，如果资源还未加载，会自动加载。
    //由于本函数中使用了CTrafficMonitorApp::DPI函数，因此本函数必须确保在CTrafficMonitorApp::DPIFromWindow之后调用
    HICON GetMenuIcon(UINT id);

    void AutoSelectNotifyIcon();

    bool IsCheckingForUpdate() const { return m_checking_update; }      //是否正在检查更新

    void InitOpenHardwareLibInThread();     //开启一个后台线程初始化OpenHardwareMonitor
    static bool IsPawnIoInstalled();        //the driver that is needed for the CPU and mainboard temperatures
    void InstallPawnIoInThread();           //installs it with winget in the background and restarts the hardware monitoring
    std::atomic<bool> m_installing_pawnio{};
    void UpdateOpenHardwareMonitorEnableState();    //更新硬件监控的启用/禁用状态

    //void UpdateTaskbarWndMenu();      //更新任务栏窗口右键菜单
    bool IsForceShowNotifyIcon();       //是否需要强制显示通知区图标

    std::wstring GetPlauginTooltipInfo() const;
    bool IsTaksbarItemDisplayed(CommonDisplayItem item) const;

    void SendSettingsToPlugin();    //向所有插件发送当前的选项设置

    //更新插件子菜单
    //plugin_cmd_start_index: 插件命令在菜单中的起始位置
    static void UpdatePluginMenu(CMenu* pMenu, ITMPlugin* plugin, int plugin_cmd_start_index);

    void CheckWindows11Taskbar();
    bool IsWindows11Taskbar() const { return m_is_windows11_taskbar; }

    bool DPIFromRect(const RECT& rect, UINT* out_dpi_x, UINT* out_dpi_y);

    virtual unsigned int GetThemeColor() const override;
    void SetThemeColor(COLORREF color);

private:
    //int m_no_multistart_warning_time{};       //用于设置在开机后多长时间内不弹出“已经有一个程序正在运行”的警告提示
    bool m_no_multistart_warning{};         //如果为false，则永远都不会弹出“已经有一个程序正在运行”的警告提示
    bool m_exit_when_start_by_restart_manager{ true };      //如果程序被Windows重启管理器重新启动，则退出程序
    int m_dpi{ 96 };

    std::atomic<bool> m_checking_update{ false };        //是否正在检查更新
    std::atomic<bool> m_manual_check_requested{ false }; //检查过程中用户又手动检查了一次，检查完成后需要按手动检查显示结果
    std::atomic<bool> m_installing_update{ false };      //是否正在安装更新
    std::wstring m_skip_update_version;
    CAppUpdater::UpdateInfo m_update_to_install;
    CCriticalSection m_update_critical;
    CAppUpdater::UpdateInfo m_update_info;  //最近一次检查更新得到的信息
    std::wstring m_update_error;            //最近一次检查更新失败的原因
    std::wstring m_update_install_error;    //最近一次安装更新失败的原因
    static UINT InstallUpdateThreadFunc(LPVOID lpParam);

    std::map<UINT, HICON> m_menu_icons;      //菜单图标资源。key是图标资源的ID，vlaue是图标的句柄

    ULONG_PTR m_gdiplusToken{};

    bool m_is_windows11_taskbar{ false };  //是否为Windows11的任务栏
    COLORREF m_theme_color{};

    CCriticalSection m_notice_critical;
    std::deque<UserNotice> m_user_notices;   //待显示的通知

    //处理已有实例正在运行的情况。如果已有实例已退出、无响应或卡在退出过程中，则尝试接管并返回true；如果已有一个正常运行的实例，返回false
    bool AcquireSingleInstance(HANDLE hMutex, bool wait_for_exit);
    //释放硬件监控库。限定等待时间，防止托管代码在退出时卡住导致进程无法退出
    void ReleaseHardwareMonitor();
    bool m_hardware_monitor_release_timeout{ false };

// 重写
public:
    virtual BOOL InitInstance();

    // 实现

    DECLARE_MESSAGE_MAP()
    afx_msg void OnHelp();
    afx_msg void OnFrequentyAskedQuestions();
    afx_msg void OnUpdateLog();
    virtual int ExitInstance();

    // 通过 ITrafficMonitor 继承
private:
    virtual int GetAPIVersion() override;
    virtual const wchar_t* GetVersion() override;
    double GetMonitorValue(MonitorItem item) override;
    virtual const wchar_t* GetMonitorValueString(MonitorItem item, int is_main_window = false) override;
    virtual const wchar_t* GetStringRes(const wchar_t* key, const wchar_t* section) override;
public:
    void ShowNotifyMessage(const wchar_t* strMsg) override;
    unsigned short GetLanguageId() const override;
    const wchar_t* GetPluginConfigDir() const override;
    int GetDPI(DPIType type) const override;
    virtual void* GetMainWindowHwnd() override;
    virtual void* GetTaskbarWindowHwnd() override;
};

extern CTrafficMonitorApp theApp;
