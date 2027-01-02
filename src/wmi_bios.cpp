#include "wmi_bios.h"

#include <comdef.h>
#include <wbemidl.h>

#include <algorithm>
#include <cstring>
#include <sstream>

namespace badomen {

namespace {

template <typename T>
void SafeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

HRESULT MakeByteSafeArrayVariant(const uint8_t* bytes, size_t count, VARIANT& out_var) {
    VariantInit(&out_var);
    SAFEARRAYBOUND bound{};
    bound.lLbound = 0;
    bound.cElements = static_cast<ULONG>(count);

    SAFEARRAY* sa = SafeArrayCreate(VT_UI1, 1, &bound);
    if (!sa) {
        return E_OUTOFMEMORY;
    }

    if (count > 0 && bytes) {
        void* raw = nullptr;
        HRESULT hr = SafeArrayAccessData(sa, &raw);
        if (FAILED(hr)) {
            SafeArrayDestroy(sa);
            return hr;
        }
        std::memcpy(raw, bytes, count);
        SafeArrayUnaccessData(sa);
    }

    out_var.vt = VT_ARRAY | VT_UI1;
    out_var.parray = sa;
    return S_OK;
}

bool ExtractByteArray(const VARIANT& var, std::vector<uint8_t>& out) {
    out.clear();
    if (var.vt == VT_NULL || var.vt == VT_EMPTY) {
        return true;
    }
    if ((var.vt & VT_ARRAY) == 0 || !var.parray) {
        return false;
    }

    VARTYPE elem_type = var.vt & VT_TYPEMASK;
    LONG lbound = 0;
    LONG ubound = -1;
    if (FAILED(SafeArrayGetLBound(var.parray, 1, &lbound)) ||
        FAILED(SafeArrayGetUBound(var.parray, 1, &ubound))) {
        return false;
    }
    if (ubound < lbound) {
        return true;
    }

    size_t count = static_cast<size_t>(ubound - lbound + 1);
    out.resize(count);

    if (elem_type == VT_UI1 || elem_type == VT_I1) {
        void* raw = nullptr;
        if (FAILED(SafeArrayAccessData(var.parray, &raw))) {
            return false;
        }
        std::memcpy(out.data(), raw, count);
        SafeArrayUnaccessData(var.parray);
        return true;
    }

    if (elem_type == VT_I4 || elem_type == VT_UI4) {
        int32_t* raw = nullptr;
        if (FAILED(SafeArrayAccessData(var.parray, reinterpret_cast<void**>(&raw)))) {
            return false;
        }
        for (size_t i = 0; i < count; ++i) {
            out[i] = static_cast<uint8_t>(raw[i] & 0xFF);
        }
        SafeArrayUnaccessData(var.parray);
        return true;
    }

    return false;
}

std::wstring TrimWhitespace(std::wstring s) {
    while (!s.empty() && (s.front() == L' ' || s.front() == L'\t' || s.front() == L'\r' || s.front() == L'\n')) {
        s.erase(s.begin());
    }
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'\r' || s.back() == L'\n')) {
        s.pop_back();
    }
    return s;
}

std::wstring GetWmiStringProp(IWbemClassObject* obj, const wchar_t* name) {
    VARIANT vt;
    VariantInit(&vt);
    std::wstring result;
    if (SUCCEEDED(obj->Get(name, 0, &vt, nullptr, nullptr))) {
        if (vt.vt == VT_BSTR && vt.bstrVal) {
            result = TrimWhitespace(vt.bstrVal);
        }
        VariantClear(&vt);
    }
    return result;
}

uint64_t GetWmiUInt64Prop(IWbemClassObject* obj, const wchar_t* name) {
    VARIANT vt;
    VariantInit(&vt);
    uint64_t val = 0;
    if (SUCCEEDED(obj->Get(name, 0, &vt, nullptr, nullptr))) {
        switch (vt.vt) {
            case VT_I4:   val = static_cast<uint64_t>(static_cast<uint32_t>(vt.lVal)); break;
            case VT_UI4:  val = static_cast<uint64_t>(vt.ulVal); break;
            case VT_I2:   if (vt.iVal > 0) val = static_cast<uint64_t>(vt.iVal); break;
            case VT_UI2:  val = static_cast<uint64_t>(vt.uiVal); break;
            case VT_UI1:  val = static_cast<uint64_t>(vt.bVal); break;
            case VT_I8:   if (vt.llVal > 0) val = static_cast<uint64_t>(vt.llVal); break;
            case VT_UI8:  val = vt.ullVal; break;
            case VT_BSTR:
                if (vt.bstrVal) val = _wcstoui64(vt.bstrVal, nullptr, 10);
                break;
            default: break;
        }
        VariantClear(&vt);
    }
    return val;
}

const wchar_t* SmbiosMemoryTypeName(uint64_t code) {
    switch (code) {
        case 20: return L"DDR";
        case 21: return L"DDR2";
        case 24: return L"DDR3";
        case 26: return L"DDR4";
        case 27: return L"LPDDR";
        case 28: return L"LPDDR2";
        case 29: return L"LPDDR3";
        case 30: return L"LPDDR4";
        case 34: return L"DDR5";
        case 35: return L"LPDDR5";
        default: return L"RAM";
    }
}

bool GetWmiBoolProp(IWbemClassObject* obj, const wchar_t* name, bool def_val) {
    VARIANT vt;
    VariantInit(&vt);
    bool result = def_val;
    if (SUCCEEDED(obj->Get(name, 0, &vt, nullptr, nullptr))) {
        if (vt.vt == VT_BOOL) {
            result = (vt.boolVal != VARIANT_FALSE);
        }
        VariantClear(&vt);
    }
    return result;
}

bool ExtractUInt32(const VARIANT& vt, uint32_t& out) {
    switch (vt.vt) {
        case VT_I4:
            out = static_cast<uint32_t>(vt.lVal);
            return true;
        case VT_UI4:
            out = static_cast<uint32_t>(vt.ulVal);
            return true;
        case VT_I2:
            out = static_cast<uint32_t>(vt.iVal);
            return true;
        case VT_UI2:
            out = static_cast<uint32_t>(vt.uiVal);
            return true;
        case VT_UI1:
            out = static_cast<uint32_t>(vt.bVal);
            return true;
        case VT_BSTR:
            if (vt.bstrVal) {
                out = static_cast<uint32_t>(wcstoul(vt.bstrVal, nullptr, 10));
                return true;
            }
            return false;
        default:
            return false;
    }
}

HRESULT ConnectNamespace(const wchar_t* ns, IWbemLocator*& out_loc, IWbemServices*& out_svc) {
    out_loc = nullptr;
    out_svc = nullptr;

    HRESULT hr = CoCreateInstance(
        CLSID_WbemLocator,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_IWbemLocator,
        reinterpret_cast<void**>(&out_loc));
    if (FAILED(hr)) {
        return hr;
    }

    BSTR bstr_ns = SysAllocString(ns);
    hr = out_loc->ConnectServer(
        bstr_ns,
        nullptr,
        nullptr,
        nullptr,
        0,
        nullptr,
        nullptr,
        &out_svc);
    SysFreeString(bstr_ns);

    if (FAILED(hr)) {
        SafeRelease(out_loc);
        return hr;
    }

    hr = CoSetProxyBlanket(
        out_svc,
        RPC_C_AUTHN_WINNT,
        RPC_C_AUTHZ_NONE,
        nullptr,
        RPC_C_AUTHN_LEVEL_CALL,
        RPC_C_IMP_LEVEL_IMPERSONATE,
        nullptr,
        EOAC_NONE);
    if (FAILED(hr)) {
        SafeRelease(out_svc);
        SafeRelease(out_loc);
        return hr;
    }

    return S_OK;
}

}  // namespace

ComScope::ComScope(DWORD coinit) {
    hr_ = CoInitializeEx(nullptr, coinit);
    if (SUCCEEDED(hr_)) {
        initialized_ = true;
    } else if (hr_ == RPC_E_CHANGED_MODE) {
        hr_ = S_OK;
    }

    if (SUCCEEDED(hr_)) {
        HRESULT sec_hr = CoInitializeSecurity(
            nullptr,
            -1,
            nullptr,
            nullptr,
            RPC_C_AUTHN_LEVEL_DEFAULT,
            RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr,
            EOAC_NONE,
            nullptr);
        if (FAILED(sec_hr) && sec_hr != RPC_E_TOO_LATE) {
            hr_ = sec_hr;
        }
    }
}

ComScope::~ComScope() {
    if (initialized_) {
        CoUninitialize();
    }
}

bool IsProcessElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elev{};
    DWORD size = sizeof(elev);
    bool elevated = false;
    if (GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &size)) {
        elevated = (elev.TokenIsElevated != 0);
    }
    CloseHandle(token);
    return elevated;
}

std::wstring FormatHResult(HRESULT hr) {
    if (hr == static_cast<HRESULT>(0x80041003L) || hr == E_ACCESSDENIED) {
        return L"Access denied (0x80041003) - run as Administrator";
    }
    if (hr == static_cast<HRESULT>(0x80041002L)) {
        return L"WMI object/class not found (0x80041002) - HP BIOS WMI not present";
    }
    if (hr == static_cast<HRESULT>(0x8004100EL)) {
        return L"Invalid WMI namespace (0x8004100E)";
    }
    wchar_t buf[64];
    swprintf_s(buf, L"HRESULT 0x%08X", static_cast<unsigned int>(hr));
    return buf;
}

const wchar_t* BiosReturnCodeName(uint32_t code) {
    switch (code) {
        case 0: return L"OK";
        case 1: return L"Unspecified BIOS error";
        case 2: return L"Wrong WMI signature";
        case 3: return L"Unsupported command";
        case 4: return L"Unsupported command type";
        case 5: return L"Invalid data size";
        default: return L"Unknown BIOS error";
    }
}

std::wstring DescribeBiosEvent(const BiosEvent& ev) {
    if (ev.event_id == bios_event::kEventHotkey && ev.event_data == bios_event::kDataOmenKey) {
        return L"OMEN Key Pressed";
    }
    if (ev.event_id == bios_event::kEventPerfHotkeyFnP && ev.event_data == bios_event::kDataPerfHotkeyFnP) {
        return L"Fn+P Performance Hotkey";
    }
    if (ev.event_id == bios_event::kEventBacklightFnF4) {
        return ev.event_data ? L"Fn+F4 Keyboard Backlight ON" : L"Fn+F4 Keyboard Backlight OFF";
    }
    std::wostringstream oss;
    oss << L"BIOS Event (ID=" << ev.event_id << L", Data=0x"
        << std::hex << std::uppercase << ev.event_data << L")";
    return oss.str();
}

bool QuerySystemInfo(SystemInfo& out, std::wstring& err) {
    out = SystemInfo{};
    IWbemLocator* loc = nullptr;
    IWbemServices* svc = nullptr;
    HRESULT hr = ConnectNamespace(L"ROOT\\CIMV2", loc, svc);
    if (FAILED(hr)) {
        err = L"Failed to connect to root\\cimv2: " + FormatHResult(hr);
        return false;
    }

    BSTR lang = SysAllocString(L"WQL");
    auto query_rows = [&](const wchar_t* wql, auto fn) {
        IEnumWbemClassObject* enumerator = nullptr;
        BSTR q = SysAllocString(wql);
        HRESULT qhr = svc->ExecQuery(
            lang, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &enumerator);
        SysFreeString(q);
        if (SUCCEEDED(qhr) && enumerator) {
            IWbemClassObject* obj = nullptr;
            ULONG ret = 0;
            while (enumerator->Next(WBEM_INFINITE, 1, &obj, &ret) == S_OK && obj) {
                bool cont = fn(obj);
                SafeRelease(obj);
                if (!cont) break;
            }
            SafeRelease(enumerator);
        }
    };

    query_rows(L"SELECT Manufacturer, Model, SystemSKUNumber FROM Win32_ComputerSystem",
               [&](IWbemClassObject* obj) {
                   out.manufacturer = GetWmiStringProp(obj, L"Manufacturer");
                   out.model = GetWmiStringProp(obj, L"Model");
                   out.sku = GetWmiStringProp(obj, L"SystemSKUNumber");
                   return false;
               });

    query_rows(L"SELECT Product FROM Win32_BaseBoard",
               [&](IWbemClassObject* obj) {
                   out.baseboard_product = GetWmiStringProp(obj, L"Product");
                   return false;
               });

    query_rows(L"SELECT SMBIOSBIOSVersion FROM Win32_BIOS",
               [&](IWbemClassObject* obj) {
                   out.bios_version = GetWmiStringProp(obj, L"SMBIOSBIOSVersion");
                   return false;
               });

    query_rows(L"SELECT Caption, BuildNumber FROM Win32_OperatingSystem",
               [&](IWbemClassObject* obj) {
                   out.os_caption = GetWmiStringProp(obj, L"Caption");
                   out.os_build = GetWmiStringProp(obj, L"BuildNumber");
                   return false;
               });

    query_rows(L"SELECT Name, NumberOfCores, NumberOfLogicalProcessors, MaxClockSpeed, L2CacheSize, L3CacheSize FROM Win32_Processor",
               [&](IWbemClassObject* obj) {
                   out.cpu_name = GetWmiStringProp(obj, L"Name");
                   out.cpu_cores = static_cast<uint32_t>(GetWmiUInt64Prop(obj, L"NumberOfCores"));
                   out.cpu_threads = static_cast<uint32_t>(GetWmiUInt64Prop(obj, L"NumberOfLogicalProcessors"));
                   out.cpu_max_mhz = static_cast<uint32_t>(GetWmiUInt64Prop(obj, L"MaxClockSpeed"));
                   out.cpu_l2_kb = static_cast<uint32_t>(GetWmiUInt64Prop(obj, L"L2CacheSize"));
                   out.cpu_l3_kb = static_cast<uint32_t>(GetWmiUInt64Prop(obj, L"L3CacheSize"));
                   return false;
               });

    query_rows(L"SELECT Name, DriverVersion, AdapterRAM FROM Win32_VideoController",
               [&](IWbemClassObject* obj) {
                   std::wstring name = GetWmiStringProp(obj, L"Name");
                   if (!name.empty()) {
                       out.gpus.push_back(name);
                       GpuAdapterInfo ga{};
                       ga.name = std::move(name);
                       ga.driver_version = GetWmiStringProp(obj, L"DriverVersion");
                       ga.adapter_ram_mb = GetWmiUInt64Prop(obj, L"AdapterRAM") / (1024ULL * 1024ULL);
                       out.gpu_adapters.push_back(std::move(ga));
                   }
                   return true;
               });

    query_rows(L"SELECT DeviceLocator, Capacity, ConfiguredClockSpeed, Speed, Manufacturer, PartNumber, SMBIOSMemoryType FROM Win32_PhysicalMemory",
               [&](IWbemClassObject* obj) {
                   MemoryModuleInfo mm{};
                   mm.slot = GetWmiStringProp(obj, L"DeviceLocator");
                   mm.manufacturer = GetWmiStringProp(obj, L"Manufacturer");
                   mm.part_number = GetWmiStringProp(obj, L"PartNumber");
                   mm.capacity_mb = GetWmiUInt64Prop(obj, L"Capacity") / (1024ULL * 1024ULL);
                   uint64_t spd = GetWmiUInt64Prop(obj, L"ConfiguredClockSpeed");
                   if (spd == 0) spd = GetWmiUInt64Prop(obj, L"Speed");
                   mm.speed_mhz = static_cast<uint32_t>(spd);
                   mm.memory_type = SmbiosMemoryTypeName(GetWmiUInt64Prop(obj, L"SMBIOSMemoryType"));
                   if (mm.capacity_mb > 0) {
                       out.memory_modules.push_back(std::move(mm));
                   }
                   return true;
               });

    query_rows(L"SELECT Model, Size, InterfaceType FROM Win32_DiskDrive",
               [&](IWbemClassObject* obj) {
                   StorageDriveInfo sd{};
                   sd.model = GetWmiStringProp(obj, L"Model");
                   sd.interface_type = GetWmiStringProp(obj, L"InterfaceType");
                   sd.size_gb = GetWmiUInt64Prop(obj, L"Size") / 1000000000ULL;
                   if (!sd.model.empty()) {
                       out.storage_drives.push_back(std::move(sd));
                   }
                   return true;
               });

    // Detect desktop vs laptop chassis via SMBIOS ChassisTypes (3..7,13,15,16 = desktop; 8..10,14,30..32 = mobile).
    bool chassis_seen = false;
    bool chassis_desktop = false;
    query_rows(L"SELECT ChassisTypes FROM Win32_SystemEnclosure",
               [&](IWbemClassObject* obj) {
                   VARIANT vt;
                   VariantInit(&vt);
                   if (SUCCEEDED(obj->Get(L"ChassisTypes", 0, &vt, nullptr, nullptr))) {
                       if ((vt.vt & VT_ARRAY) && vt.parray) {
                           LONG lb = 0, ub = -1;
                           if (SUCCEEDED(SafeArrayGetLBound(vt.parray, 1, &lb)) &&
                               SUCCEEDED(SafeArrayGetUBound(vt.parray, 1, &ub))) {
                               for (LONG i = lb; i <= ub; ++i) {
                                   LONG code = 0;
                                   if ((vt.vt & VT_TYPEMASK) == VT_I4 || (vt.vt & VT_TYPEMASK) == VT_UI4) {
                                       SafeArrayGetElement(vt.parray, &i, &code);
                                   } else if ((vt.vt & VT_TYPEMASK) == VT_I2 || (vt.vt & VT_TYPEMASK) == VT_UI2) {
                                       USHORT u16 = 0;
                                       SafeArrayGetElement(vt.parray, &i, &u16);
                                       code = u16;
                                   }
                                   if (code > 0) {
                                       chassis_seen = true;
                                       if ((code >= 3 && code <= 7) || code == 13 || code == 15 || code == 16) {
                                           chassis_desktop = true;
                                       }
                                   }
                               }
                           }
                       }
                       VariantClear(&vt);
                   }
                   return !chassis_seen;
               });
    if (chassis_seen) {
        out.is_desktop = chassis_desktop;
    } else {
        std::wstring up = out.model;
        for (auto& ch : up) ch = static_cast<wchar_t>(towupper(ch));
        out.is_desktop = (up.find(L"DESKTOP") != std::wstring::npos ||
                          up.find(L"25L") != std::wstring::npos ||
                          up.find(L"30L") != std::wstring::npos ||
                          up.find(L"35L") != std::wstring::npos ||
                          up.find(L"40L") != std::wstring::npos ||
                          up.find(L"45L") != std::wstring::npos);
    }

    SysFreeString(lang);
    SafeRelease(svc);
    SafeRelease(loc);
    return true;
}

bool QueryInstrumentedBiosSettings(std::vector<BiosSettingItem>& out, std::wstring& err) {
    out.clear();
    IWbemLocator* loc = nullptr;
    IWbemServices* svc = nullptr;
    HRESULT hr = ConnectNamespace(L"ROOT\\HP\\InstrumentedBIOS", loc, svc);
    if (FAILED(hr)) {
        err = L"root\\hp\\instrumentedBIOS unavailable: " + FormatHResult(hr);
        return false;
    }

    IEnumWbemClassObject* enumerator = nullptr;
    BSTR lang = SysAllocString(L"WQL");
    BSTR q = SysAllocString(L"SELECT Name, Value, IsReadOnly FROM HP_BIOSSetting");
    hr = svc->ExecQuery(
        lang, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &enumerator);
    SysFreeString(lang);
    SysFreeString(q);

    if (SUCCEEDED(hr) && enumerator) {
        IWbemClassObject* obj = nullptr;
        ULONG ret = 0;
        while (enumerator->Next(WBEM_INFINITE, 1, &obj, &ret) == S_OK && obj) {
            BiosSettingItem item{};
            item.name = GetWmiStringProp(obj, L"Name");
            item.value = GetWmiStringProp(obj, L"Value");
            item.read_only = GetWmiBoolProp(obj, L"IsReadOnly", true);
            if (!item.name.empty()) {
                out.push_back(std::move(item));
            }
            SafeRelease(obj);
        }
        SafeRelease(enumerator);
    } else {
        err = L"HP_BIOSSetting query failed: " + FormatHResult(hr);
    }

    SafeRelease(svc);
    SafeRelease(loc);
    return SUCCEEDED(hr);
}

HpWmiBios::~HpWmiBios() {
    Disconnect();
}

void HpWmiBios::StopEventWatch() {
    SafeRelease(event_enum_);
}

void HpWmiBios::Disconnect() {
    StopEventWatch();
    for (auto*& p : in_params_def_) SafeRelease(p);
    for (auto*& bm : bstr_methods_) {
        if (bm) {
            SysFreeString(bm);
            bm = nullptr;
        }
    }
    if (bstr_path_) {
        SysFreeString(bstr_path_);
        bstr_path_ = nullptr;
    }
    if (secu_sa_) {
        SafeArrayDestroy(static_cast<SAFEARRAY*>(secu_sa_));
        secu_sa_ = nullptr;
    }
    SafeRelease(cls_datain_);
    SafeRelease(cls_bintm_);
    SafeRelease(services_);
    SafeRelease(locator_);
    instance_path_.clear();
    connected_ = false;
}

uint32_t HpWmiBios::RoundPayloadSize(size_t size) {
    if (size == 0) return 0;
    if (size <= 4) return 4;
    if (size <= 128) return 128;
    if (size <= 1024) return 1024;
    return 4096;
}

const wchar_t* HpWmiBios::MethodNameForOutSize(uint32_t out_size) {
    if (out_size == 0) return L"hpqBIOSInt0";
    if (out_size <= 4) return L"hpqBIOSInt4";
    if (out_size <= 128) return L"hpqBIOSInt128";
    if (out_size <= 1024) return L"hpqBIOSInt1024";
    return L"hpqBIOSInt4096";
}

HRESULT HpWmiBios::Connect(std::wstring& err) {
    Disconnect();

    HRESULT hr = ConnectNamespace(L"ROOT\\WMI", locator_, services_);
    if (FAILED(hr)) {
        err = L"Failed to connect to root\\wmi: " + FormatHResult(hr);
        return hr;
    }

    IEnumWbemClassObject* enumerator = nullptr;
    BSTR lang = SysAllocString(L"WQL");
    BSTR query = SysAllocString(L"SELECT __RELPATH FROM hpqBIntM");
    hr = services_->ExecQuery(
        lang,
        query,
        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
        nullptr,
        &enumerator);
    SysFreeString(lang);
    SysFreeString(query);

    if (FAILED(hr)) {
        err = L"Failed to query hpqBIntM: " + FormatHResult(hr);
        Disconnect();
        return hr;
    }

    IWbemClassObject* obj = nullptr;
    ULONG returned = 0;
    hr = enumerator->Next(WBEM_INFINITE, 1, &obj, &returned);
    SafeRelease(enumerator);

    if (FAILED(hr)) {
        err = L"Failed to enumerate hpqBIntM: " + FormatHResult(hr);
        Disconnect();
        return hr;
    }
    if (returned == 0 || !obj) {
        err = L"No hpqBIntM WMI instance found (is this an HP system?).";
        Disconnect();
        return static_cast<HRESULT>(0x80041002L);
    }

    instance_path_ = GetWmiStringProp(obj, L"__RELPATH");
    SafeRelease(obj);

    if (instance_path_.empty()) {
        err = L"Could not resolve hpqBIntM __RELPATH.";
        Disconnect();
        return E_FAIL;
    }

    // Class definitions and per-bucket method parameter proxies are cached lazily
    // in EnsureMethodReady() on first Execute(), avoiding unused COM proxies on
    // event-only connections and unused payload buckets.
    connected_ = true;
    return S_OK;
}

HRESULT HpWmiBios::EnsureMethodReady(int bucket_idx) {
    if (bucket_idx < 0 || bucket_idx >= 5 || !connected_ || !services_) {
        return E_UNEXPECTED;
    }

    if (!cls_bintm_) {
        BSTR bstr_bintm = SysAllocString(L"hpqBIntM");
        if (!bstr_bintm) return E_OUTOFMEMORY;
        HRESULT hr = services_->GetObject(bstr_bintm, 0, nullptr, &cls_bintm_, nullptr);
        SysFreeString(bstr_bintm);
        if (FAILED(hr) || !cls_bintm_) {
            return FAILED(hr) ? hr : E_UNEXPECTED;
        }
    }

    if (!cls_datain_) {
        BSTR bstr_datain = SysAllocString(L"hpqBDataIn");
        if (!bstr_datain) return E_OUTOFMEMORY;
        HRESULT hr = services_->GetObject(bstr_datain, 0, nullptr, &cls_datain_, nullptr);
        SysFreeString(bstr_datain);
        if (FAILED(hr) || !cls_datain_) {
            return FAILED(hr) ? hr : E_UNEXPECTED;
        }
    }

    if (!bstr_path_) {
        bstr_path_ = SysAllocString(instance_path_.c_str());
        if (!bstr_path_) return E_OUTOFMEMORY;
    }

    if (!bstr_methods_[bucket_idx]) {
        static const wchar_t* const kNames[5] = {
            L"hpqBIOSInt0", L"hpqBIOSInt4", L"hpqBIOSInt128", L"hpqBIOSInt1024", L"hpqBIOSInt4096"
        };
        bstr_methods_[bucket_idx] = SysAllocString(kNames[bucket_idx]);
        if (!bstr_methods_[bucket_idx]) return E_OUTOFMEMORY;
    }

    if (!in_params_def_[bucket_idx]) {
        HRESULT hr = cls_bintm_->GetMethod(
            bstr_methods_[bucket_idx], 0, &in_params_def_[bucket_idx], nullptr);
        if (FAILED(hr) || !in_params_def_[bucket_idx]) {
            return FAILED(hr) ? hr : E_UNEXPECTED;
        }
    }

    if (!secu_sa_) {
        static const uint8_t kSecu[4] = {0x53, 0x45, 0x43, 0x55};
        VARIANT vt_secu;
        HRESULT hr = MakeByteSafeArrayVariant(kSecu, 4, vt_secu);
        if (FAILED(hr)) return hr;
        secu_sa_ = vt_secu.parray;
    }

    return S_OK;
}

HRESULT HpWmiBios::StartEventWatch(std::wstring& err) {
    StopEventWatch();
    if (!connected_ || !services_) {
        err = L"Not connected to root\\wmi.";
        return E_UNEXPECTED;
    }

    BSTR lang = SysAllocString(L"WQL");
    BSTR q = SysAllocString(L"SELECT * FROM hpqBEvnt");
    HRESULT hr = services_->ExecNotificationQuery(
        lang,
        q,
        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
        nullptr,
        &event_enum_);
    SysFreeString(lang);
    SysFreeString(q);

    if (FAILED(hr)) {
        err = L"Failed to subscribe to hpqBEvnt: " + FormatHResult(hr);
        return hr;
    }

    // Best-effort proxy blanket on the notification enumerator proxy.
    if (event_enum_) {
        (void)CoSetProxyBlanket(
            event_enum_,
            RPC_C_AUTHN_WINNT,
            RPC_C_AUTHZ_NONE,
            nullptr,
            RPC_C_AUTHN_LEVEL_CALL,
            RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr,
            EOAC_NONE);
    }
    return S_OK;
}

bool HpWmiBios::PollEvent(BiosEvent& out_ev, LONG timeout_ms, HRESULT* out_hr) {
    out_ev = BiosEvent{};
    if (!event_enum_) {
        if (out_hr) *out_hr = E_UNEXPECTED;
        return false;
    }

    IWbemClassObject* obj = nullptr;
    ULONG ret = 0;
    HRESULT hr = event_enum_->Next(timeout_ms, 1, &obj, &ret);
    if (out_hr) *out_hr = hr;

    if (hr == WBEM_S_NO_ERROR && ret == 1 && obj) {
        VARIANT vt_id, vt_data;
        VariantInit(&vt_id);
        VariantInit(&vt_data);
        if (SUCCEEDED(obj->Get(L"EventID", 0, &vt_id, nullptr, nullptr))) {
            ExtractUInt32(vt_id, out_ev.event_id);
            VariantClear(&vt_id);
        }
        if (SUCCEEDED(obj->Get(L"EventData", 0, &vt_data, nullptr, nullptr))) {
            ExtractUInt32(vt_data, out_ev.event_data);
            VariantClear(&vt_data);
        }
        SafeRelease(obj);
        return true;
    }
    SafeRelease(obj);
    if ((FAILED(hr) || hr == WBEM_S_FALSE) && !out_hr && timeout_ms > 0) {
        Sleep(static_cast<DWORD>(std::min<LONG>(timeout_ms, 500)));
    }
    return false;
}

WmiBiosResult HpWmiBios::Execute(
    uint32_t command,
    uint32_t command_type,
    const std::vector<uint8_t>& in_data,
    uint32_t out_size) {
    WmiBiosResult res{};

    if (!connected_ || !services_) {
        res.hresult = E_UNEXPECTED;
        res.error_message = L"Not connected to HP BIOS WMI interface.";
        return res;
    }

    if (in_data.size() > 4096) {
        res.hresult = E_INVALIDARG;
        res.error_message = L"BIOS WMI input payload exceeds 4096-byte maximum.";
        return res;
    }

    const wchar_t* method_name = MethodNameForOutSize(out_size);
    const int bucket_idx = (out_size == 0) ? 0 : (out_size <= 4 ? 1 : (out_size <= 128 ? 2 : (out_size <= 1024 ? 3 : 4)));
    const uint32_t padded_in_size = RoundPayloadSize(in_data.size());

    uint8_t stack_buf[128]{};
    std::vector<uint8_t> heap_buf;
    uint8_t* padded_ptr = nullptr;
    if (padded_in_size > 0) {
        if (padded_in_size <= sizeof(stack_buf)) {
            padded_ptr = stack_buf;
        } else {
            heap_buf.assign(padded_in_size, 0);
            padded_ptr = heap_buf.data();
        }
        if (!in_data.empty()) {
            std::memcpy(padded_ptr, in_data.data(), in_data.size());
        }
    }

    IWbemClassObject* in_params = nullptr;
    IWbemClassObject* data_in = nullptr;
    IWbemClassObject* out_params = nullptr;

    HRESULT hr = EnsureMethodReady(bucket_idx);
    if (SUCCEEDED(hr)) {
        hr = in_params_def_[bucket_idx]->SpawnInstance(0, &in_params);
    }
    if (SUCCEEDED(hr)) {
        hr = cls_datain_->SpawnInstance(0, &data_in);
    }

    // Populate hpqBDataIn fields: Sign="SECU", Command, CommandType, Size, hpqBData.
    if (SUCCEEDED(hr)) {
        VARIANT vt_sign;
        VariantInit(&vt_sign);
        vt_sign.vt = VT_ARRAY | VT_UI1;
        vt_sign.parray = static_cast<SAFEARRAY*>(secu_sa_);
        // Put copies the [in] VARIANT; secu_sa_ remains owned by HpWmiBios until Disconnect().
        hr = data_in->Put(L"Sign", 0, &vt_sign, 0);
    }
    if (SUCCEEDED(hr)) {
        VARIANT vt;
        VariantInit(&vt);
        vt.vt = VT_I4;
        vt.lVal = static_cast<LONG>(command);
        hr = data_in->Put(L"Command", 0, &vt, 0);
    }
    if (SUCCEEDED(hr)) {
        VARIANT vt;
        VariantInit(&vt);
        vt.vt = VT_I4;
        vt.lVal = static_cast<LONG>(command_type);
        hr = data_in->Put(L"CommandType", 0, &vt, 0);
    }
    if (SUCCEEDED(hr)) {
        VARIANT vt;
        VariantInit(&vt);
        vt.vt = VT_I4;
        vt.lVal = static_cast<LONG>(padded_in_size);
        hr = data_in->Put(L"Size", 0, &vt, 0);
    }
    if (SUCCEEDED(hr)) {
        VARIANT vt_buf;
        hr = MakeByteSafeArrayVariant(padded_ptr, padded_in_size, vt_buf);
        if (SUCCEEDED(hr)) {
            hr = data_in->Put(L"hpqBData", 0, &vt_buf, 0);
            VariantClear(&vt_buf);
        }
    }

    if (SUCCEEDED(hr)) {
        VARIANT vt_in;
        VariantInit(&vt_in);
        vt_in.vt = VT_UNKNOWN;
        vt_in.punkVal = data_in;
        data_in->AddRef();
        hr = in_params->Put(L"InData", 0, &vt_in, 0);
        VariantClear(&vt_in);
    }

    if (SUCCEEDED(hr)) {
        hr = services_->ExecMethod(
            bstr_path_,
            bstr_methods_[bucket_idx],
            0,
            nullptr,
            in_params,
            &out_params,
            nullptr);
    }

    res.hresult = hr;

    if (SUCCEEDED(hr)) {
        if (!out_params) {
            hr = E_UNEXPECTED;
        } else {
            VARIANT vt_out;
            VariantInit(&vt_out);
            hr = out_params->Get(L"OutData", 0, &vt_out, nullptr, nullptr);
            if (SUCCEEDED(hr)) {
                if (vt_out.vt == VT_UNKNOWN && vt_out.punkVal) {
                    IWbemClassObject* out_obj = nullptr;
                    hr = vt_out.punkVal->QueryInterface(IID_IWbemClassObject, reinterpret_cast<void**>(&out_obj));
                    if (SUCCEEDED(hr) && out_obj) {
                        VARIANT vt_rc;
                        VariantInit(&vt_rc);
                        if (SUCCEEDED(out_obj->Get(L"rwReturnCode", 0, &vt_rc, nullptr, nullptr))) {
                            ExtractUInt32(vt_rc, res.bios_return_code);
                            VariantClear(&vt_rc);
                        }

                        if (out_size > 0) {
                            VARIANT vt_data;
                            VariantInit(&vt_data);
                            if (SUCCEEDED(out_obj->Get(L"Data", 0, &vt_data, nullptr, nullptr))) {
                                ExtractByteArray(vt_data, res.data);
                                VariantClear(&vt_data);
                            }
                        }
                        SafeRelease(out_obj);
                    }
                } else {
                    hr = E_UNEXPECTED;
                }
            }
            VariantClear(&vt_out);
        }
        res.hresult = hr;
    }

    if (FAILED(res.hresult)) {
        res.error_message = L"WMI " + std::wstring(method_name) + L" failed: " + FormatHResult(res.hresult);
    } else if (res.bios_return_code != 0) {
        std::wostringstream oss;
        oss << L"BIOS returned code " << res.bios_return_code
            << L" (" << BiosReturnCodeName(res.bios_return_code) << L")";
        res.error_message = oss.str();
    }

    SafeRelease(out_params);
    SafeRelease(data_in);
    SafeRelease(in_params);

    return res;
}

}  // namespace badomen
