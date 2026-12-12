#pragma once

bool is_auto_start_task_active_for_this_user(std::wstring* path);
bool create_auto_start_task_for_this_user(bool runElevated);
bool delete_auto_start_task_for_this_user();

struct AutoStartTaskInfo
{
    bool exists{};              //任务是否存在
    bool enabled{};             //任务是否已启用
    bool current_definition{};  //任务是否由当前版本的定义创建（包含失败重启等设置）
    std::wstring path;          //任务执行的exe路径
};

//查询当前用户的开机自启动任务的信息
AutoStartTaskInfo query_auto_start_task_for_this_user();

//当前进程是否以管理员权限运行
bool is_process_elevated();
