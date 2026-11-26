// Media Foundation 公共工具：错误处理、字符串转换、控制台输出。
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>

#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <mfreadwrite.h>

#include <wrl/client.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

// ---------------------------------------------------------------------------
// 字符串
// ---------------------------------------------------------------------------
std::string ToUtf8(const std::wstring& text);
std::wstring ToWide(const std::string& text);

// "0x80070057: 参数错误" 这种可读形式。
// Media Foundation 的错误码消息在 mfplat.dll 的消息表里，系统消息表查不到，
// 所以这里普通查不到时会再去 mfplat.dll 里查一次。
std::wstring FormatHResult(HRESULT hr);

// 视频子类型 GUID 的可读名字，例如 MFVideoFormat_NV12 -> "NV12"。
std::wstring FormatVideoSubtype(REFGUID subtype);

// ---------------------------------------------------------------------------
// 错误处理：失败就抛 MfException，带调用表达式和源码行号
// ---------------------------------------------------------------------------
class MfException : public std::runtime_error {
public:
    MfException(HRESULT hr, std::string message)
        : std::runtime_error(std::move(message)), hr_(hr) {}

    HRESULT code() const noexcept { return hr_; }

private:
    HRESULT hr_;
};

[[noreturn]] void ThrowMf(HRESULT hr, const char* expression, const char* file, int line);

#define MF_CHECK(expression)                                                  \
    do {                                                                      \
        const HRESULT hr_ = (expression);                                     \
        if (FAILED(hr_)) ThrowMf(hr_, #expression, __FILE__, __LINE__);       \
    } while (false)

// ---------------------------------------------------------------------------
// 控制台输出（统一走 UTF-8，中文不乱码）
// ---------------------------------------------------------------------------
void ConsoleOut(const std::string& utf8);
void ConsoleOutLine(const std::string& utf8 = std::string());
void ConsoleError(const std::string& utf8);
// ---------------------------------------------------------------------------
// 进程权限自检
// 摄像头/麦克风这类设备只对"正常桌面进程"开放：低完整性（Low）、受限令牌
// （WRITE_RESTRICTED）、AppContainer 里运行的进程会被 Windows 直接拒绝。
// 出错时把这几个值打出来，比只报 0x80070005 有用得多。
// ---------------------------------------------------------------------------
struct ProcessRestriction {
    DWORD integrityLevel = 0;     // 0x1000=Low 0x2000=Medium 0x3000=High
    DWORD restrictedSidCount = 0; // >0 表示是受限令牌
    bool appContainer = false;

    bool IsRestricted() const {
        return integrityLevel < 0x2000 || restrictedSidCount > 0 || appContainer;
    }
};

ProcessRestriction QueryProcessRestriction();
std::wstring DescribeIntegrityLevel(DWORD integrityRid);  // "Low" / "Medium" / "High"
std::wstring DescribeProcessRestriction();
