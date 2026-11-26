#include "dshow_probe.h"

DShowProbeResult ProbeDirectShowDevice(int index) {
    DShowProbeResult result;

    ComPtr<ICreateDevEnum> deviceEnumerator;
    HRESULT hr = CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&deviceEnumerator));
    if (FAILED(hr)) {
        result.enumerateHr = hr;
        return result;
    }

    ComPtr<IEnumMoniker> monikers;
    hr = deviceEnumerator->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, &monikers, 0);
    result.enumerateHr = hr;
    if (hr != S_OK) {
        // S_FALSE 表示这一类设备一个都没有
        return result;
    }

    int current = 0;
    ComPtr<IMoniker> moniker;
    while (monikers->Next(1, &moniker, nullptr) == S_OK) {
        ++result.deviceCount;

        if (current == index) {
            ComPtr<IPropertyBag> properties;
            if (SUCCEEDED(moniker->BindToStorage(nullptr, nullptr, IID_PPV_ARGS(&properties)))) {
                VARIANT value;
                VariantInit(&value);
                if (SUCCEEDED(properties->Read(L"FriendlyName", &value, nullptr))) {
                    if (value.bstrVal != nullptr) result.firstName = value.bstrVal;
                    VariantClear(&value);
                }
            }

            ComPtr<IBaseFilter> filter;
            result.bindHr = moniker->BindToObject(nullptr, nullptr, IID_PPV_ARGS(&filter));
            if (SUCCEEDED(result.bindHr)) {
                ComPtr<IAMStreamConfig> streamConfig;
                result.capsHr = filter.As(&streamConfig);
                if (SUCCEEDED(result.capsHr)) {
                    int count = 0;
                    int size = 0;
                    result.capsHr = streamConfig->GetNumberOfCapabilities(&count, &size);
                    result.capabilityCount = count;
                }
            }
            return result;
        }

        ++current;
        moniker.Reset();
    }
    return result;
}
