#include "stdafx.h"
#include "AppUpdater.h"
#include "Common.h"
#include "SimpleXML.h"
#include <filesystem>
#include <memory>
#include <bcrypt.h>
#include <wincrypt.h>
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "crypt32.lib")

namespace fs = std::filesystem;

const wchar_t* CAppUpdater::OLD_FILE_SUFFIX = L".tmupdate-old";

static const size_t MAX_UPDATE_INFO_SIZE = 1024 * 1024;             //update.xml最大1MB
static const size_t MAX_SIGNATURE_SIZE = 4096;                      //update.xml.sig最大4KB
static const size_t MAX_PACKAGE_SIZE = 300 * 1024 * 1024;           //更新包最大300MB

///////////////////////////////////////////////////////////////////////////////////
// update.xml 签名公钥
//
// CI 使用仓库机密 UPDATE_SIGNING_KEY 中的 RSA 私钥，以 RSA-PSS / SHA-256（盐长度32字节）对 update.xml 的原始字节签名，
// 并把签名作为发行版附件 update.xml.sig 上传。程序只接受能用下面任意一个公钥验证通过的 update.xml。
// 生成密钥对以及替换此处公钥的方法见 docs/release-signing.md。
// 可以同时列出多个公钥（例如更换密钥期间），任意一个验证通过即可。
//
// The public key(s) that update.xml must be signed with (RSA-PSS, SHA-256, 32-byte salt).
// See docs/release-signing.md: paste the PEM public key ("-----BEGIN PUBLIC KEY-----") here as C string literals, one per line.
static const char* const UPDATE_SIGNING_PUBLIC_KEYS[] =
{
    // Project update signing key (RSA 3072), added 2026-12-13. Private key: GitHub secret UPDATE_SIGNING_KEY.
    "-----BEGIN PUBLIC KEY-----\n"
    "MIIBojANBgkqhkiG9w0BAQEFAAOCAY8AMIIBigKCAYEAt7fxqJohGb0u6QWqs04U\n"
    "hhWyzCVsD4ZCf27UIC46I9/aT7e+glucO9n5bYzgude4yMPB6o+QSxYg6e9DEwKO\n"
    "t68BB/HuMc/InGhMxCGK+aJP6ksj/0TY7TdityJyj9x/c7tZWPuBmOueSIYrCNzm\n"
    "yW4pia4mxq/Nl7EzX7o1s7swggVLmWCg9Mxqxs1Vsn/pUZYQNoCF8L0ANndnvfi1\n"
    "CNNH948Qtc7S5XRedZucrROCbEP+v+37YnrzdUD5Pj5WIqgU8D8Wvptffp0SzYfK\n"
    "MmIBKMHysDz5Qv7WE6K8uguJ84z+f0DVFBcipJ7hyfXxny2DX03xS2ouEosNzAwd\n"
    "KzmEbmYtsnbas+fp/a0Fmg/XfcSNPxVQmxzYut0pP3NklZzAZtJQfxr3Z6M1qFUe\n"
    "L4SX6OeiZMR1zZZe13bWCLCDB9lq8vKg2+JzArpRsaSpKiUwhKqikJeygtfD8zoH\n"
    "Eb2+ZuUQHS7Ui8n4XP7VCztGb+ckjQwQj7c8LyEVnQYpAgMBAAE=\n"
    "-----END PUBLIC KEY-----\n",
};

static const char* const PLACEHOLDER_KEY_MARKER = "REPLACE_WITH_UPDATE_SIGNING_PUBLIC_KEY";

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
#if defined _M_ARM64EC     //ARM64EC同时定义了_M_X64，必须先判断
    tag += L"arm64ec";
#elif defined _M_X64
    tag += L"x64";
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

std::wstring CAppUpdater::GetUpdateSignatureUrl()
{
    return GetUpdateInfoUrl() + L".sig";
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
        if (pFile == nullptr)
        {
            error = L"Cannot open " + url;
            session.Close();
            return false;
        }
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
// 签名校验

//把PEM格式的RSA公钥（SubjectPublicKeyInfo，"-----BEGIN PUBLIC KEY-----"）导入为BCrypt密钥。失败返回NULL
static BCRYPT_KEY_HANDLE ImportRsaPublicKey(BCRYPT_ALG_HANDLE hAlg, const char* pem)
{
    DWORD der_size = 0;
    if (!CryptStringToBinaryA(pem, 0, CRYPT_STRING_BASE64HEADER, NULL, &der_size, NULL, NULL) || der_size == 0)
        return NULL;
    std::vector<BYTE> der(der_size);
    if (!CryptStringToBinaryA(pem, 0, CRYPT_STRING_BASE64HEADER, der.data(), &der_size, NULL, NULL))
        return NULL;

    CERT_PUBLIC_KEY_INFO* key_info = nullptr;
    DWORD key_info_size = 0;
    if (!CryptDecodeObjectEx(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO, der.data(), der_size, CRYPT_DECODE_ALLOC_FLAG, NULL, &key_info, &key_info_size))
        return NULL;

    BCRYPT_KEY_HANDLE hKey = NULL;
    BCRYPT_RSAKEY_BLOB* blob = nullptr;
    DWORD blob_size = 0;
    //把PKCS#1 RSAPublicKey转换为BCRYPT_RSAPUBLIC_BLOB
    if (key_info->Algorithm.pszObjId != nullptr && strcmp(key_info->Algorithm.pszObjId, szOID_RSA_RSA) == 0
        && key_info->PublicKey.cUnusedBits == 0
        && CryptDecodeObjectEx(X509_ASN_ENCODING, CNG_RSA_PUBLIC_KEY_BLOB, key_info->PublicKey.pbData, key_info->PublicKey.cbData,
            CRYPT_DECODE_ALLOC_FLAG, NULL, &blob, &blob_size))
    {
        //不接受小于2048位的密钥
        if (blob_size >= sizeof(BCRYPT_RSAKEY_BLOB) && blob->Magic == BCRYPT_RSAPUBLIC_MAGIC && blob->BitLength >= 2048)
        {
            if (!BCRYPT_SUCCESS(BCryptImportKeyPair(hAlg, NULL, BCRYPT_RSAPUBLIC_BLOB, &hKey, reinterpret_cast<PUCHAR>(blob), blob_size, 0)))
                hKey = NULL;
        }
        LocalFree(blob);
    }
    LocalFree(key_info);
    return hKey;
}

static bool Sha256(const std::string& data, BYTE(&hash)[32])
{
    bool succeed = false;
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    if (BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0))
        && BCRYPT_SUCCESS(BCryptCreateHash(hAlg, &hHash, NULL, 0, NULL, 0, 0))
        && BCRYPT_SUCCESS(BCryptHashData(hHash, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())), static_cast<ULONG>(data.size()), 0))
        && BCRYPT_SUCCESS(BCryptFinishHash(hHash, hash, sizeof(hash), 0)))
    {
        succeed = true;
    }
    if (hHash)
        BCryptDestroyHash(hHash);
    if (hAlg)
        BCryptCloseAlgorithmProvider(hAlg, 0);
    return succeed;
}

bool CAppUpdater::VerifyUpdateInfoSignature(const std::string& data, const std::string& signature, std::wstring& error)
{
    if (data.empty() || data.size() > MAX_UPDATE_INFO_SIZE || signature.empty() || signature.size() > MAX_SIGNATURE_SIZE)
    {
        error = L"The update information has an invalid signature.";
        return false;
    }
    BYTE hash[32]{};
    if (!Sha256(data, hash))
    {
        error = L"Failed to verify the update signature (hash).";
        return false;
    }
    BCRYPT_ALG_HANDLE hAlg = NULL;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_RSA_ALGORITHM, NULL, 0)))
    {
        error = L"Failed to verify the update signature (RSA provider).";
        return false;
    }

    int configured_keys = 0;
    int usable_keys = 0;
    bool verified = false;
    for (const char* pem : UPDATE_SIGNING_PUBLIC_KEYS)
    {
        if (strstr(pem, PLACEHOLDER_KEY_MARKER) != nullptr)
            continue;
        configured_keys++;
        BCRYPT_KEY_HANDLE hKey = ImportRsaPublicKey(hAlg, pem);
        if (hKey == NULL)
            continue;
        usable_keys++;
        BCRYPT_PSS_PADDING_INFO padding{ BCRYPT_SHA256_ALGORITHM, 32 };
        NTSTATUS status = BCryptVerifySignature(hKey, &padding, hash, sizeof(hash),
            reinterpret_cast<PUCHAR>(const_cast<char*>(signature.data())), static_cast<ULONG>(signature.size()), BCRYPT_PAD_PSS);
        BCryptDestroyKey(hKey);
        if (BCRYPT_SUCCESS(status))
        {
            verified = true;
            break;
        }
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);

    if (verified)
        return true;
    if (configured_keys == 0)
        error = L"No update signing key is configured in this build (see docs/release-signing.md).";
    else if (usable_keys == 0)
        error = L"The update signing key in this build is invalid.";
    else
        error = L"The update information has an invalid signature.";
    return false;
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

    //CI生成update.xml时对内容进行了XML转义，换行写为&#10;（&amp;必须最后处理）
    CString notes = info.notes.c_str();
    notes.Replace(L"&#10;", L"\r\n");
    notes.Replace(L"&#13;", L"");
    notes.Replace(L"&lt;", L"<");
    notes.Replace(L"&gt;", L">");
    notes.Replace(L"&quot;", L"\"");
    notes.Replace(L"&apos;", L"'");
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
    std::string signature;
    if (!HttpGet(GetUpdateSignatureUrl(), MAX_SIGNATURE_SIZE, [&](const char* data, UINT size) {
        signature.append(data, size);
        return true;
    }, error))
    {
        error = L"Cannot download the update signature: " + error;
        return false;
    }
    //先校验签名，校验通过后才解析内容。签名针对update.xml的原始字节
    if (!VerifyUpdateInfoSignature(content, signature, error))
        return false;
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

//程序目录下用于更新的临时目录和标记文件。
//暂存目录放在程序目录中而不是%TEMP%中：当程序安装在Program Files中时，只有管理员才能写入，
//避免没有管理员权限的其他进程在校验之后替换更新包中的文件（完整版以管理员权限运行）
static const wchar_t* UPDATE_STAGING_DIR = L".tmupdate";
static const wchar_t* UPDATE_MARKER_FILE = L".tmupdate-inprogress";
static const wchar_t* NEW_FILE_SUFFIX = L".tmupdate-new";

static bool HasSuffix(const std::wstring& name, const wchar_t* suffix)
{
    size_t len = wcslen(suffix);
    return name.size() > len && _wcsicmp(name.c_str() + name.size() - len, suffix) == 0;
}

//收集程序目录中（两层以内，不包括暂存目录）带有指定后缀的文件
static std::vector<fs::path> FindFilesWithSuffix(const std::wstring& module_dir, const wchar_t* suffix)
{
    std::vector<fs::path> result;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(module_dir, fs::directory_options::skip_permission_denied, ec);
        it != fs::recursive_directory_iterator(); it.increment(ec))
    {
        if (ec)
            break;
        if (it->is_directory(ec))
        {
            //只检查两层以内（skins、plugins等），并跳过暂存目录
            if (it.depth() >= 2 || _wcsicmp(it->path().filename().c_str(), UPDATE_STAGING_DIR) == 0)
                it.disable_recursion_pending();
            continue;
        }
        if (HasSuffix(it->path().filename().wstring(), suffix))
            result.push_back(it->path());
    }
    return result;
}

static fs::path StripSuffix(const fs::path& path, const wchar_t* suffix)
{
    std::wstring str = path.wstring();
    return fs::path(str.substr(0, str.size() - wcslen(suffix)));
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

    //准备暂存目录。如果旧的暂存目录无法删除，不能继续（否则旧文件可能会混入）
    fs::path work_dir = fs::path(module_dir) / UPDATE_STAGING_DIR;
    std::error_code ec;
    fs::remove_all(work_dir, ec);
    if (ec || fs::exists(work_dir, ec))
    {
        error = L"Cannot clean the temporary folder: " + work_dir.wstring();
        return false;
    }
    fs::create_directories(work_dir / L"files", ec);
    if (ec)
    {
        error = L"Cannot create the temporary folder: " + work_dir.wstring();
        return false;
    }
    SetFileAttributesW(work_dir.c_str(), FILE_ATTRIBUTE_HIDDEN);
    auto cleanup_work_dir = [&]() {
        std::error_code ec2;
        fs::remove_all(work_dir, ec2);
    };

    //下载并校验
    std::wstring zip_path = (work_dir / L"package.zip").wstring();
    if (!DownloadFile(info.package_url, zip_path, error))
    {
        cleanup_work_dir();
        return false;
    }
    std::wstring sha256 = FileSha256(zip_path);
    if (sha256.empty() || _wcsicmp(sha256.c_str(), info.package_sha256.c_str()) != 0)
    {
        error = L"The downloaded file is damaged (checksum mismatch).";
        cleanup_work_dir();
        return false;
    }

    //解压
    fs::path extract_dir = work_dir / L"files";
    if (!ExtractZip(zip_path, extract_dir.wstring(), error))
    {
        cleanup_work_dir();
        return false;
    }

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
            cleanup_work_dir();
            return false;
        }
    }

    //收集需要复制的文件。TrafficMonitor.exe放在最后替换，这样只要exe还是旧版本，就说明替换没有完成
    std::vector<fs::path> relative_files;
    for (auto it = fs::recursive_directory_iterator(content_dir, ec); it != fs::recursive_directory_iterator(); it.increment(ec))
    {
        if (ec)
            break;
        if (it->is_regular_file(ec))
        {
            fs::path rel = fs::relative(it->path(), content_dir, ec);
            if (!ec && !rel.empty() && !IsProtectedFile(rel) && _wcsicmp(rel.c_str(), L"TrafficMonitor.exe") != 0)
                relative_files.push_back(rel);
        }
    }
    if (ec)
    {
        error = L"Failed to read the update package.";
        cleanup_work_dir();
        return false;
    }
    relative_files.push_back(L"TrafficMonitor.exe");

    fs::path dest_root = fs::path(module_dir);

    //第一步：把所有新文件复制到目标位置旁边（*.tmupdate-new）。这一步不改动任何现有文件，失败时直接删除已复制的文件
    std::vector<fs::path> new_files;
    auto remove_new_files = [&]() {
        for (const auto& file : new_files)
            DeleteFileW(file.c_str());
    };
    for (const auto& rel : relative_files)
    {
        fs::path dest = dest_root / rel;
        fs::create_directories(dest.parent_path(), ec);
        fs::path new_file = dest.wstring() + NEW_FILE_SUFFIX;
        if (!CopyFileW((content_dir / rel).c_str(), new_file.c_str(), FALSE))
        {
            error = L"Cannot copy " + new_file.wstring() + L" (error " + std::to_wstring(GetLastError()) + L").";
            remove_new_files();
            cleanup_work_dir();
            return false;
        }
        new_files.push_back(new_file);
    }
    cleanup_work_dir();

    //第二步：写入标记文件，然后逐个重命名替换（旧文件改名为*.tmupdate-old，新文件改名为正式名称），每个文件只需要两次重命名。
    //如果这一步被中断（例如关机），下次启动时RecoverOrCleanupUpdate会根据是否还有*.tmupdate-new文件来回滚或完成清理
    fs::path marker = dest_root / UPDATE_MARKER_FILE;
    {
        HANDLE hMarker = CreateFileW(marker.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, NULL);
        if (hMarker == INVALID_HANDLE_VALUE)
        {
            error = L"Cannot write to the program folder.";
            remove_new_files();
            return false;
        }
        FlushFileBuffers(hMarker);
        CloseHandle(hMarker);
    }
    for (const auto& new_file : new_files)
    {
        fs::path dest = StripSuffix(new_file, NEW_FILE_SUFFIX);
        std::wstring old_file = dest.wstring() + OLD_FILE_SUFFIX;
        if (fs::exists(dest, ec))
        {
            DeleteFileW(old_file.c_str());
            if (!MoveFileExW(dest.c_str(), old_file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            {
                error = L"Cannot replace " + dest.wstring() + L" (error " + std::to_wstring(GetLastError()) + L").";
                RecoverOrCleanupUpdate(module_dir);     //回滚
                return false;
            }
        }
        if (!MoveFileExW(new_file.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            error = L"Cannot replace " + dest.wstring() + L" (error " + std::to_wstring(GetLastError()) + L").";
            RecoverOrCleanupUpdate(module_dir);     //回滚
            return false;
        }
    }
    //全部替换完成
    DeleteFileW(marker.c_str());
    return true;
}

bool CAppUpdater::RecoverOrCleanupUpdate(const std::wstring& module_dir)
{
    bool rolled_back = false;
    std::error_code ec;
    fs::path marker = fs::path(module_dir) / UPDATE_MARKER_FILE;
    std::vector<fs::path> new_files = FindFilesWithSuffix(module_dir, NEW_FILE_SUFFIX);
    if (fs::exists(marker, ec) && !new_files.empty())
    {
        //替换过程被中断：恢复旧文件
        for (const auto& old_file : FindFilesWithSuffix(module_dir, OLD_FILE_SUFFIX))
        {
            fs::path dest = StripSuffix(old_file, OLD_FILE_SUFFIX);
            MoveFileExW(old_file.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        }
        rolled_back = true;
    }
    //删除未使用的新文件和旧文件（旧文件可能仍在被刚刚退出的进程使用，删除失败时下次启动再删）
    for (const auto& file : new_files)
        DeleteFileW(file.c_str());
    if (!rolled_back)
    {
        for (const auto& file : FindFilesWithSuffix(module_dir, OLD_FILE_SUFFIX))
            DeleteFileW(file.c_str());
    }
    DeleteFileW(marker.c_str());
    fs::remove_all(fs::path(module_dir) / UPDATE_STAGING_DIR, ec);
    return rolled_back;
}
