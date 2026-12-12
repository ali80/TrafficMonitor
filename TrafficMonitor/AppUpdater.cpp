#include "stdafx.h"
#include "AppUpdater.h"
#include "Common.h"
#include "SimpleXML.h"
#include <filesystem>
#include <memory>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")

namespace fs = std::filesystem;

const wchar_t* CAppUpdater::OLD_FILE_SUFFIX = L".tmupdate-old";

static const size_t MAX_UPDATE_INFO_SIZE = 1024 * 1024;             //update.xml最大1MB
static const size_t MAX_PACKAGE_SIZE = 300 * 1024 * 1024;           //更新包最大300MB

///////////////////////////////////////////////////////////////////////////////////
// 版本号

static std::vector<unsigned long> SplitVersion(const std::wstring& version)
{
    std::vector<unsigned long> parts;
    std::wstring str = version;
    //允许以 v/V 开头，例如 "v1.86.1"
    if (!str.empty() && (str[0] == L'v' || str[0] == L'V'))
        str = str.substr(1);
    size_t start = 0;
    while (start <= str.size())
    {
        size_t end = str.find(L'.', start);
        std::wstring part = str.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
        //只取每一段开头的数字部分（忽略 "-beta" 等后缀）
        unsigned long value = 0;
        for (wchar_t ch : part)
        {
            if (ch < L'0' || ch > L'9')
                break;
            value = value * 10 + (ch - L'0');
        }
        parts.push_back(value);
        if (end == std::wstring::npos)
            break;
        start = end + 1;
    }
    //去掉末尾的0，使 "1.86" 和 "1.86.0" 相等
    while (!parts.empty() && parts.back() == 0)
        parts.pop_back();
    return parts;
}

int CAppUpdater::CompareVersion(const std::wstring& a, const std::wstring& b)
{
    std::vector<unsigned long> va = SplitVersion(a);
    std::vector<unsigned long> vb = SplitVersion(b);
    size_t count = max(va.size(), vb.size());
    for (size_t i = 0; i < count; i++)
    {
        unsigned long x = (i < va.size() ? va[i] : 0);
        unsigned long y = (i < vb.size() ? vb[i] : 0);
        if (x != y)
            return x > y ? 1 : -1;
    }
    return 0;
}

std::wstring CAppUpdater::GetPackageTag()
{
    std::wstring tag;
#ifdef WITHOUT_TEMPERATURE
    tag = L"lite_";
#else
    tag = L"full_";
#endif
#ifdef _M_X64
    tag += L"x64";
#elif defined _M_ARM64EC
    tag += L"arm64ec";
#else
    tag += L"x86";
#endif
    return tag;
}

std::wstring CAppUpdater::GetUpdateInfoUrl()
{
    //GitHub会把 releases/latest/download/<文件名> 重定向到最新发行版中的同名文件
    return std::wstring(L"https://github.com/") + UPDATE_GITHUB_REPO + L"/releases/latest/download/update.xml";
}

std::wstring CAppUpdater::GetReleasesPageUrl()
{
    return std::wstring(L"https://github.com/") + UPDATE_GITHUB_REPO + L"/releases/latest";
}

bool CAppUpdater::IsTrustedDownloadUrl(const std::wstring& url)
{
    //只允许下载本项目在GitHub上的发行版文件
    std::wstring prefix = std::wstring(L"https://github.com/") + UPDATE_GITHUB_REPO + L"/releases/download/";
    if (url.size() <= prefix.size() || _wcsnicmp(url.c_str(), prefix.c_str(), prefix.size()) != 0)
        return false;
    //不允许路径跳转和查询参数等
    if (url.find(L"..") != std::wstring::npos || url.find_first_of(L"?#\\\"' ") != std::wstring::npos)
        return false;
    return true;
}

///////////////////////////////////////////////////////////////////////////////////
// 网络

//发送GET请求。数据写入output回调，返回false表示中止
static bool HttpGet(const std::wstring& url, size_t max_size, const std::function<bool(const char*, UINT)>& output, std::wstring& error)
{
    bool succeed = false;
    CInternetSession session(_T("TrafficMonitor-Updater"));
    CStdioFile* pFile = nullptr;
    try
    {
        session.SetOption(INTERNET_OPTION_CONNECT_TIMEOUT, 15000);
        session.SetOption(INTERNET_OPTION_SEND_TIMEOUT, 15000);
        session.SetOption(INTERNET_OPTION_RECEIVE_TIMEOUT, 30000);
        pFile = session.OpenURL(url.c_str(), 1, INTERNET_FLAG_TRANSFER_BINARY | INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_SECURE);
        CHttpFile* pHttpFile = DYNAMIC_DOWNCAST(CHttpFile, pFile);
        DWORD status_code = 0;
        if (pHttpFile != nullptr)
            pHttpFile->QueryInfoStatusCode(status_code);
        if (pHttpFile == nullptr || status_code != HTTP_STATUS_OK)
        {
            error = L"HTTP status " + std::to_wstring(status_code) + L" (" + url + L")";
        }
        else
        {
            std::unique_ptr<char[]> buffer(new char[64 * 1024]);
            size_t total = 0;
            succeed = true;
            while (true)
            {
                UINT read = pFile->Read(buffer.get(), 64 * 1024);
                if (read == 0)
                    break;
                total += read;
                if (total > max_size)
                {
                    error = L"The downloaded file is too large.";
                    succeed = false;
                    break;
                }
                if (!output(buffer.get(), read))
                {
                    error = L"Failed to write the downloaded data.";
                    succeed = false;
                    break;
                }
            }
        }
        pFile->Close();
    }
    catch (CInternetException* e)
    {
        TCHAR msg[512]{};
        e->GetErrorMessage(msg, 512);
        error = msg;
        if (error.empty())
            error = L"Network error " + std::to_wstring(e->m_dwError);
        e->Delete();
        succeed = false;
    }
    delete pFile;
    session.Close();
    return succeed;
}

bool CAppUpdater::DownloadFile(const std::wstring& url, const std::wstring& file_path, std::wstring& error)
{
    HANDLE hFile = CreateFileW(file_path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        error = L"Cannot create file: " + file_path;
        return false;
    }
    bool succeed = HttpGet(url, MAX_PACKAGE_SIZE, [&](const char* data, UINT size) {
        DWORD written = 0;
        return WriteFile(hFile, data, size, &written, NULL) && written == size;
    }, error);
    CloseHandle(hFile);
    if (!succeed)
        DeleteFileW(file_path.c_str());
    return succeed;
}

///////////////////////////////////////////////////////////////////////////////////
// 更新信息

bool CAppUpdater::ParseUpdateInfo(const std::wstring& xml_content, UpdateInfo& info, std::wstring& error)
{
    CSimpleXML xml;
    xml.LoadXMLContentDirect(xml_content);
    info.version = xml.GetNode(L"version", L"update");
    info.release_page = xml.GetNode(L"release_page", L"update");
    info.notes = xml.GetNode(L"notes", L"update");
    std::wstring tag = GetPackageTag();
    info.package_url = xml.GetNode(L"url", tag.c_str());
    info.package_sha256 = xml.GetNode(L"sha256", tag.c_str());

    //版本号只能包含数字、字母、点和短横线
    if (info.version.empty() || info.version.size() > 32)
    {
        error = L"Invalid update information (no version).";
        return false;
    }
    for (wchar_t ch : info.version)
    {
        if (!iswalnum(ch) && ch != L'.' && ch != L'-')
        {
            error = L"Invalid update information (bad version).";
            return false;
        }
    }
    //没有当前程序对应的更新包时，只能打开发行版页面手动更新
    if (!info.package_url.empty() && !IsTrustedDownloadUrl(info.package_url))
    {
        error = L"Invalid update information (untrusted download link).";
        return false;
    }
    if (!info.package_sha256.empty())
    {
        if (info.package_sha256.size() != 64 || info.package_sha256.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos)
        {
            error = L"Invalid update information (bad checksum).";
            return false;
        }
    }
    std::wstring release_prefix = std::wstring(L"https://github.com/") + UPDATE_GITHUB_REPO + L"/";
    if (info.release_page.empty() || _wcsnicmp(info.release_page.c_str(), release_prefix.c_str(), release_prefix.size()) != 0)
        info.release_page = GetReleasesPageUrl();

    CString notes = info.notes.c_str();
    notes.Replace(L"\\n", L"\r\n");
    notes.Replace(L"&lt;", L"<");
    notes.Replace(L"&gt;", L">");
    notes.Replace(L"&amp;", L"&");
    info.notes = notes.GetString();
    return true;
}

bool CAppUpdater::FetchLatest(UpdateInfo& info, std::wstring& error)
{
    std::string content;
    if (!HttpGet(GetUpdateInfoUrl(), MAX_UPDATE_INFO_SIZE, [&](const char* data, UINT size) {
        content.append(data, size);
        return true;
    }, error))
    {
        return false;
    }
    std::wstring xml = CCommon::StrToUnicode(content.c_str(), true);
    return ParseUpdateInfo(xml, info, error);
}

///////////////////////////////////////////////////////////////////////////////////
// 安装

std::wstring CAppUpdater::FileSha256(const std::wstring& file_path)
{
    std::wstring result;
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    HANDLE hFile = CreateFileW(file_path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
        return result;
    if (BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0))
        && BCRYPT_SUCCESS(BCryptCreateHash(hAlg, &hHash, NULL, 0, NULL, 0, 0)))
    {
        std::unique_ptr<BYTE[]> buffer(new BYTE[64 * 1024]);
        bool ok = true;
        DWORD read = 0;
        while (ReadFile(hFile, buffer.get(), 64 * 1024, &read, NULL) && read > 0)
        {
            if (!BCRYPT_SUCCESS(BCryptHashData(hHash, buffer.get(), read, 0)))
            {
                ok = false;
                break;
            }
        }
        BYTE hash[32]{};
        if (ok && BCRYPT_SUCCESS(BCryptFinishHash(hHash, hash, sizeof(hash), 0)))
        {
            wchar_t hex[3];
            for (BYTE b : hash)
            {
                swprintf_s(hex, L"%02x", b);
                result += hex;
            }
        }
    }
    if (hHash)
        BCryptDestroyHash(hHash);
    if (hAlg)
        BCryptCloseAlgorithmProvider(hAlg, 0);
    CloseHandle(hFile);
    return result;
}

//以隐藏窗口运行一个命令并等待结束，返回进程的退出代码是否为0
static bool RunHidden(const std::wstring& command_line, DWORD timeout_ms)
{
    STARTUPINFOW si{ sizeof(STARTUPINFOW) };
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = command_line;
    if (!CreateProcessW(NULL, &cmd[0], NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi))
        return false;
    DWORD exit_code = 1;
    if (WaitForSingleObject(pi.hProcess, timeout_ms) == WAIT_OBJECT_0)
        GetExitCodeProcess(pi.hProcess, &exit_code);
    else
        TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return exit_code == 0;
}

static bool ExtractZip(const std::wstring& zip_path, const std::wstring& dest_dir, std::wstring& error)
{
    //优先使用Windows 10自带的tar.exe（支持zip），否则使用PowerShell的Expand-Archive
    wchar_t sys_dir[MAX_PATH]{};
    GetSystemDirectoryW(sys_dir, MAX_PATH);
    wchar_t win_dir[MAX_PATH]{};
    GetWindowsDirectoryW(win_dir, MAX_PATH);
    std::vector<std::wstring> tar_candidates{ std::wstring(sys_dir) + L"\\tar.exe", std::wstring(win_dir) + L"\\Sysnative\\tar.exe" };
    for (const auto& tar : tar_candidates)
    {
        if (CCommon::FileExist(tar.c_str()))
        {
            std::wstring cmd = L"\"" + tar + L"\" -xf \"" + zip_path + L"\" -C \"" + dest_dir + L"\"";
            if (RunHidden(cmd, 120000))
                return true;
        }
    }

    auto ps_quote = [](std::wstring str) {
        size_t pos = 0;
        while ((pos = str.find(L'\'', pos)) != std::wstring::npos)
        {
            str.insert(pos, 1, L'\'');
            pos += 2;
        }
        return L"'" + str + L"'";
    };
    std::wstring ps = std::wstring(sys_dir) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    std::wstring cmd = L"\"" + ps + L"\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"Expand-Archive -LiteralPath "
        + ps_quote(zip_path) + L" -DestinationPath " + ps_quote(dest_dir) + L" -Force\"";
    if (RunHidden(cmd, 180000))
        return true;

    error = L"Failed to extract the update package.";
    return false;
}

//更新时不覆盖的文件（用户数据）
static bool IsProtectedFile(const fs::path& relative_path)
{
    std::wstring name = relative_path.filename().wstring();
    std::wstring ext = relative_path.extension().wstring();
    for (const wchar_t* protected_name : { L"config.ini", L"global_cfg.ini", L"history_traffic.dat", L"plugin_guard.ini" })
    {
        if (_wcsicmp(name.c_str(), protected_name) == 0)
            return true;
    }
    if (_wcsicmp(ext.c_str(), L".log") == 0 || _wcsicmp(ext.c_str(), L".dmp") == 0)
        return true;
    return false;
}

bool CAppUpdater::IsDirectoryWritable(const std::wstring& dir)
{
    std::wstring test_file = dir + L"tm_write_test_" + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    HANDLE hFile = CreateFileW(test_file.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
        return false;
    CloseHandle(hFile);
    return true;
}

bool CAppUpdater::DownloadAndInstall(const UpdateInfo& info, const std::wstring& module_dir, std::wstring& error)
{
    if (info.package_url.empty() || info.package_sha256.empty())
    {
        error = L"There is no update package for this edition of TrafficMonitor.";
        return false;
    }
    if (!IsTrustedDownloadUrl(info.package_url))
    {
        error = L"Untrusted download link.";
        return false;
    }
    if (!IsDirectoryWritable(module_dir))
    {
        error = L"The program folder is not writable: " + module_dir;
        return false;
    }

    //准备临时目录
    wchar_t temp_path[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp_path);
    fs::path work_dir = fs::path(temp_path) / L"TrafficMonitorUpdate";
    std::error_code ec;
    fs::remove_all(work_dir, ec);
    fs::create_directories(work_dir / L"files", ec);
    if (ec)
    {
        error = L"Cannot create the temporary folder.";
        return false;
    }

    //下载并校验
    std::wstring zip_path = (work_dir / L"package.zip").wstring();
    if (!DownloadFile(info.package_url, zip_path, error))
        return false;
    std::wstring sha256 = FileSha256(zip_path);
    if (sha256.empty() || _wcsicmp(sha256.c_str(), info.package_sha256.c_str()) != 0)
    {
        error = L"The downloaded file is damaged (checksum mismatch).";
        return false;
    }

    //解压
    fs::path extract_dir = work_dir / L"files";
    if (!ExtractZip(zip_path, extract_dir.wstring(), error))
        return false;

    //找到包含TrafficMonitor.exe的目录（zip中可能有一层顶级目录）
    fs::path content_dir = extract_dir;
    if (!fs::exists(content_dir / L"TrafficMonitor.exe", ec))
    {
        content_dir.clear();
        for (const auto& entry : fs::directory_iterator(extract_dir, ec))
        {
            if (entry.is_directory(ec) && fs::exists(entry.path() / L"TrafficMonitor.exe", ec))
            {
                content_dir = entry.path();
                break;
            }
        }
        if (content_dir.empty())
        {
            error = L"The update package does not contain TrafficMonitor.exe.";
            return false;
        }
    }

    //收集需要复制的文件
    std::vector<fs::path> relative_files;
    for (auto it = fs::recursive_directory_iterator(content_dir, ec); it != fs::recursive_directory_iterator(); it.increment(ec))
    {
        if (ec)
            break;
        if (it->is_regular_file(ec))
        {
            fs::path rel = fs::relative(it->path(), content_dir, ec);
            if (!ec && !rel.empty() && !IsProtectedFile(rel))
                relative_files.push_back(rel);
        }
    }
    if (ec || relative_files.empty())
    {
        error = L"Failed to read the update package.";
        return false;
    }

    //替换文件。正在使用的文件不能覆盖，但可以重命名，因此先把旧文件重命名，再复制新文件。失败时回滚
    struct ReplacedFile
    {
        std::wstring dest;
        std::wstring old;
        bool had_old;
    };
    std::vector<ReplacedFile> replaced;
    auto rollback = [&]() {
        for (auto it = replaced.rbegin(); it != replaced.rend(); ++it)
        {
            DeleteFileW(it->dest.c_str());
            if (it->had_old)
                MoveFileExW(it->old.c_str(), it->dest.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    };
    fs::path dest_root = fs::path(module_dir);
    for (const auto& rel : relative_files)
    {
        fs::path src = content_dir / rel;
        fs::path dest = dest_root / rel;
        fs::create_directories(dest.parent_path(), ec);
        ReplacedFile item{ dest.wstring(), dest.wstring() + OLD_FILE_SUFFIX, false };
        if (fs::exists(dest, ec))
        {
            DeleteFileW(item.old.c_str());
            if (!MoveFileExW(item.dest.c_str(), item.old.c_str(), MOVEFILE_REPLACE_EXISTING))
            {
                error = L"Cannot replace " + item.dest + L" (error " + std::to_wstring(GetLastError()) + L").";
                rollback();
                return false;
            }
            item.had_old = true;
        }
        replaced.push_back(item);
        if (!CopyFileW(src.c_str(), item.dest.c_str(), FALSE))
        {
            error = L"Cannot copy " + item.dest + L" (error " + std::to_wstring(GetLastError()) + L").";
            rollback();
            return false;
        }
    }

    fs::remove_all(work_dir, ec);
    return true;
}

void CAppUpdater::CleanupAfterUpdate(const std::wstring& module_dir)
{
    std::error_code ec;
    std::vector<fs::path> old_files;
    for (auto it = fs::recursive_directory_iterator(module_dir, fs::directory_options::skip_permission_denied, ec);
        it != fs::recursive_directory_iterator(); it.increment(ec))
    {
        if (ec)
            break;
        //只检查程序目录下两层以内的文件（skins、plugins等），避免在便携模式下遍历过多文件
        if (it.depth() > 2)
        {
            it.disable_recursion_pending();
            continue;
        }
        std::wstring name = it->path().filename().wstring();
        size_t suffix_len = wcslen(OLD_FILE_SUFFIX);
        if (name.size() > suffix_len && _wcsicmp(name.c_str() + name.size() - suffix_len, OLD_FILE_SUFFIX) == 0)
            old_files.push_back(it->path());
    }
    for (const auto& file : old_files)
        DeleteFileW(file.c_str());
}
