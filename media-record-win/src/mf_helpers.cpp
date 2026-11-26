#include "mf_helpers.h"

#include <cstdio>
#include <cstdlib>

// ---------------------------------------------------------------------------
// 字符串转换
// ---------------------------------------------------------------------------
std::string ToUtf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                        result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring ToWide(const std::string& text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring result(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                        result.data(), size);
    return result;
}

namespace {

// 从一个模块的消息表里取 HRESULT 的说明；module 为 nullptr 时查系统消息表。
std::wstring MessageFromTable(HRESULT hr, HMODULE module) {
    DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_IGNORE_INSERTS;
    flags |= module ? FORMAT_MESSAGE_FROM_HMODULE : FORMAT_MESSAGE_FROM_SYSTEM;

    LPWSTR buffer = nullptr;
    const DWORD length = ::FormatMessageW(flags, module, static_cast<DWORD>(hr),
                                          MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                          reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::wstring text;
    if (length > 0 && buffer != nullptr) {
        text.assign(buffer, length);
        ::LocalFree(buffer);
    }
    while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' ')) {
        text.pop_back();
    }
    return text;
}

}  // namespace

std::wstring FormatHResult(HRESULT hr) {
    wchar_t code[16] = {};
    swprintf_s(code, L"0x%08X", static_cast<unsigned int>(hr));

    std::wstring message = MessageFromTable(hr, nullptr);
    if (message.empty()) {
        // Media Foundation 的错误码（0xC00D....）说明在 mfplat.dll 里。
        HMODULE mfplat = ::GetModuleHandleW(L"mfplat.dll");
        if (mfplat == nullptr) mfplat = ::LoadLibraryW(L"mfplat.dll");
        if (mfplat != nullptr) message = MessageFromTable(hr, mfplat);
    }

    std::wstring result = code;
    if (!message.empty()) {
        result += L": ";
        result += message;
    }
    return result;
}

std::wstring FormatVideoSubtype(REFGUID subtype) {
    struct Known {
        const GUID* guid;
        const wchar_t* name;
    };
    static const Known kKnown[] = {
        {&MFVideoFormat_NV12, L"NV12"},
        {&MFVideoFormat_YUY2, L"YUY2"},
        {&MFVideoFormat_YV12, L"YV12"},
        {&MFVideoFormat_IYUV, L"IYUV"},
        {&MFVideoFormat_I420, L"I420"},
        {&MFVideoFormat_RGB24, L"RGB24"},
        {&MFVideoFormat_RGB32, L"RGB32"},
        {&MFVideoFormat_ARGB32, L"ARGB32"},
        {&MFVideoFormat_MJPG, L"MJPG"},
        {&MFVideoFormat_H264, L"H264"},
        {&MFVideoFormat_HEVC, L"HEVC"},
    };
    for (const Known& item : kKnown) {
        if (*item.guid == subtype) return item.name;
    }
    wchar_t buffer[64] = {};
    swprintf_s(buffer, L"GUID{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
               subtype.Data1, subtype.Data2, subtype.Data3,
               subtype.Data4[0], subtype.Data4[1], subtype.Data4[2], subtype.Data4[3],
               subtype.Data4[4], subtype.Data4[5], subtype.Data4[6], subtype.Data4[7]);
    return buffer;
}

// ---------------------------------------------------------------------------
// 错误
// ---------------------------------------------------------------------------
void ThrowMf(HRESULT hr, const char* expression, const char* file, int line) {
    std::string message = ToUtf8(FormatHResult(hr));
    message += "  <- ";
    message += expression;
    message += "  (";
    message += file;
    message += ":";
    message += std::to_string(line);
    message += ")";
    throw MfException(hr, message);
}

// ---------------------------------------------------------------------------
// 控制台
// ---------------------------------------------------------------------------
void ConsoleOut(const std::string& utf8) {
    std::fwrite(utf8.data(), 1, utf8.size(), stdout);
    std::fflush(stdout);
}

void ConsoleOutLine(const std::string& utf8) {
    ConsoleOut(utf8);
    ConsoleOut("\n");
}

void ConsoleError(const std::string& utf8) {
    std::fwrite(utf8.data(), 1, utf8.size(), stderr);
    std::fwrite("\n", 1, 1, stderr);
    std::fflush(stderr);
}

// ---------------------------------------------------------------------------
// 进程权限自检
// ---------------------------------------------------------------------------
ProcessRestriction QueryProcessRestriction() {
    ProcessRestriction result;

    HANDLE token = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) return result;

    DWORD size = 0;
    ::GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &size);
    if (size > 0) {
        std::vector<BYTE> buffer(size);
        if (::GetTokenInformation(token, TokenIntegrityLevel, buffer.data(), size, &size)) {
            auto* label = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(buffer.data());
            if (label->Label.Sid != nullptr) {
                const UCHAR* count = ::GetSidSubAuthorityCount(label->Label.Sid);
                if (count != nullptr && *count > 0) {
                    DWORD* rid = ::GetSidSubAuthority(label->Label.Sid, *count - 1);
                    if (rid != nullptr) result.integrityLevel = *rid;
                }
            }
        }
    }

    size = 0;
    ::GetTokenInformation(token, TokenRestrictedSids, nullptr, 0, &size);
    if (size > 0) {
        std::vector<BYTE> buffer(size);
        if (::GetTokenInformation(token, TokenRestrictedSids, buffer.data(), size, &size)) {
            result.restrictedSidCount = reinterpret_cast<TOKEN_GROUPS*>(buffer.data())->GroupCount;
        }
    }

    DWORD isAppContainer = 0;
    if (::GetTokenInformation(token, TokenIsAppContainer, &isAppContainer, sizeof(isAppContainer),
                              &size)) {
        result.appContainer = (isAppContainer != 0);
    }

    ::CloseHandle(token);
    return result;
}

std::wstring DescribeIntegrityLevel(DWORD integrityRid) {
    if (integrityRid == 0) return L"未知";
    if (integrityRid < 0x1000) return L"Untrusted";
    if (integrityRid < 0x2000) return L"Low";
    if (integrityRid < 0x3000) return L"Medium";
    if (integrityRid < 0x4000) return L"High";
    return L"System";
}

std::wstring DescribeProcessRestriction() {
    const ProcessRestriction restriction = QueryProcessRestriction();
    std::wstring text = L"完整性级别 " + DescribeIntegrityLevel(restriction.integrityLevel) + L"(0x";
    wchar_t code[16] = {};
    swprintf_s(code, L"%X", restriction.integrityLevel);
    text += code;
    text += L")";
    if (restriction.restrictedSidCount > 0) {
        text += L"，受限令牌(" + std::to_wstring(restriction.restrictedSidCount) + L" 个限制 SID)";
    }
    if (restriction.appContainer) text += L"，AppContainer";
    return text;
}