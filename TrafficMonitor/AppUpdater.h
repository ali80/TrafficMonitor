#pragma once
#include <string>
#include <vector>

//程序自动更新。
//更新信息来自 GitHub Releases 中最新发行版附带的 update.xml（由CI生成），格式如下：
//<update>
//  <version>1.86.1</version>
//  <release_page>https://github.com/OWNER/REPO/releases/tag/v1.86.1</release_page>
//  <notes>...</notes>
//  <full_x64><url>https://github.com/OWNER/REPO/releases/download/...zip</url><sha256>...</sha256></full_x64>
//  <lite_x64>...</lite_x64> <full_x86>...</full_x86> <lite_x86>...</lite_x86> ...
//</update>
//update.xml 必须带有签名：同一发行版中的 update.xml.sig 是用项目私钥对 update.xml 原始字节的 RSA-PSS/SHA-256 签名，
//程序使用内置的公钥（AppUpdater.cpp 中的 UPDATE_SIGNING_PUBLIC_KEYS）校验，签名缺失或无效时视为检查失败（见 docs/release-signing.md）。
//安装时下载对应的zip包，校验SHA256，解压后替换程序目录中的文件（正在使用的文件先重命名为 *.tmupdate-old），然后重启程序。
class CAppUpdater
{
public:
    struct UpdateInfo
    {
        std::wstring version;
        std::wstring release_page;
        std::wstring notes;
        std::wstring package_url;
        std::wstring package_sha256;
    };

    //比较两个版本号（例如 "1.86" 和 "1.86.1"），按数字逐段比较。a>b返回1，a<b返回-1，相等返回0
    static int CompareVersion(const std::wstring& a, const std::wstring& b);

    //当前程序对应的更新包名称，例如 "full_x64"、"lite_x86"
    static std::wstring GetPackageTag();

    //update.xml的地址
    static std::wstring GetUpdateInfoUrl();
    //update.xml签名（update.xml.sig）的地址
    static std::wstring GetUpdateSignatureUrl();
    //发行版页面的地址
    static std::wstring GetReleasesPageUrl();

    //获取最新版本的信息（下载update.xml和update.xml.sig，签名校验通过后才解析）。成功返回true
    static bool FetchLatest(UpdateInfo& info, std::wstring& error);

    //使用内置公钥校验update.xml原始字节的签名（RSA-PSS，SHA-256，盐长度32）。校验通过返回true
    static bool VerifyUpdateInfoSignature(const std::string& data, const std::string& signature, std::wstring& error);

    //解析update.xml的内容。成功返回true
    static bool ParseUpdateInfo(const std::wstring& xml, UpdateInfo& info, std::wstring& error);

    //下载、校验并安装更新包到程序目录。成功后需要重启程序
    static bool DownloadAndInstall(const UpdateInfo& info, const std::wstring& module_dir, std::wstring& error);

    //程序启动时调用：如果上次更新的文件替换过程被中断（例如关机），恢复旧文件并返回true；
    //否则删除上次更新留下的 *.tmupdate-old 等临时文件，返回false
    static bool RecoverOrCleanupUpdate(const std::wstring& module_dir);

    //程序目录是否可以写入（安装更新需要）
    static bool IsDirectoryWritable(const std::wstring& dir);

    //计算文件的SHA256，返回小写十六进制字符串，失败返回空字符串
    static std::wstring FileSha256(const std::wstring& file_path);

    //下载文件到指定路径
    static bool DownloadFile(const std::wstring& url, const std::wstring& file_path, std::wstring& error);

    //检查下载链接是否可信（只允许本项目在GitHub上的发行版地址）
    static bool IsTrustedDownloadUrl(const std::wstring& url);

    static const wchar_t* OLD_FILE_SUFFIX;
};
