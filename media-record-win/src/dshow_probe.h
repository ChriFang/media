// DirectShow 对照探针：只用来判断"当前进程能不能打开摄像头设备"，
// 不建图、不取流。把它和 Media Foundation 的结果对比，就能区分
// "设备/占用问题" 和 "Media Foundation 特有的策略问题"。
#pragma once

#include "mf_helpers.h"

#include <dshow.h>

struct DShowProbeResult {
    HRESULT enumerateHr = E_FAIL;  // ICreateDevEnum::CreateClassEnumerator
    int deviceCount = 0;
    std::wstring firstName;
    HRESULT bindHr = E_FAIL;   // IMoniker::BindToObject —— 真正"打开设备"那一步
    HRESULT capsHr = E_FAIL;   // IAMStreamConfig::GetNumberOfCapabilities
    int capabilityCount = 0;
};

DShowProbeResult ProbeDirectShowDevice(int index);
