#include "nvapi_ctrl.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <memory>

namespace badomen {

namespace {

using FnQueryInterface = void* (*)(uint32_t);
using FnNvApiInit = int (*)();
using FnNvApiUnload = int (*)();
using FnEnumPhysicalGpus = int (*)(void** handles, uint32_t* count);
using FnGpuGetPstates20 = int (*)(void* gpu, nvapi_abi::NvPstates20InfoV2* info);
using FnGpuSetPstates20 = int (*)(void* gpu, nvapi_abi::NvPstates20InfoV2* info);
using FnDrsCreateSession = int (*)(void** session);
using FnDrsDestroySession = int (*)(void* session);
using FnDrsLoadSettings = int (*)(void* session);
using FnDrsSaveSettings = int (*)(void* session);
using FnDrsGetBaseProfile = int (*)(void* session, void** profile);
using FnDrsGetSetting = int (*)(void* session, void* profile, uint32_t setting_id, nvapi_abi::NvDrsSetting* setting);
using FnDrsSetSetting = int (*)(void* session, void* profile, nvapi_abi::NvDrsSetting* setting);

template <typename T>
T ResolveNvFn(void* query_interface_ptr, uint32_t id) {
    if (!query_interface_ptr) return nullptr;
    auto qi = reinterpret_cast<FnQueryInterface>(query_interface_ptr);
    return reinterpret_cast<T>(qi(id));
}

}  // namespace

bool IsValidMaxFrameRate(uint32_t fps) {
    return fps == 0 || (fps >= 20 && fps <= 1000);
}

uint32_t ComputeEcoTargetFps(uint32_t prior_fps) {
    // Matches HP Entry.SetNvidiaMaxFrameRate: cap at 60 FPS unless user already capped lower.
    if (prior_fps >= 20 && prior_fps < 60) {
        return prior_fps;
    }
    return 60u;
}

void SanitizeGpuClockOffsets(
    int& core_mhz,
    int& mem_mhz,
    int core_min_mhz,
    int core_max_mhz,
    int mem_min_mhz,
    int mem_max_mhz) {
    if (core_min_mhz > core_max_mhz) std::swap(core_min_mhz, core_max_mhz);
    if (mem_min_mhz > mem_max_mhz) std::swap(mem_min_mhz, mem_max_mhz);
    core_mhz = std::clamp(core_mhz, core_min_mhz, core_max_mhz);
    mem_mhz = std::clamp(mem_mhz, mem_min_mhz, mem_max_mhz);
}

nvapi_abi::NvPstates20InfoV2 BuildPstates20OffsetPayload(uint32_t domain_id, int offset_mhz) {
    // Matches HP NvidiaOC.exe exact NvAPI_GPU_SetPstates20 payload (0x21CF8, P0, 1 clock entry).
    // Clamp offset_mhz before * 1000 to prevent signed 32-bit overflow UB.
    int clamped = std::clamp(offset_mhz, -2000, 2000);
    nvapi_abi::NvPstates20InfoV2 p20{};
    p20.version = nvapi_abi::kPstates20VersionV2;
    p20.num_pstates = 1;
    p20.num_clocks = 1;
    p20.num_base_voltages = 0;
    p20.pstates[0].pstate_id = 0;
    p20.pstates[0].clocks[0].domain_id = domain_id;
    p20.pstates[0].clocks[0].freq_delta_khz.value = clamped * 1000;
    return p20;
}

NvGpuClockInfo ParsePstates20ClockInfo(const nvapi_abi::NvPstates20InfoV2& info) {
    NvGpuClockInfo out{};
    uint32_t np = std::min<uint32_t>(info.num_pstates, 16u);
    uint32_t nc = std::min<uint32_t>(info.num_clocks, 8u);
    for (uint32_t i = 0; i < np; ++i) {
        const auto& ps = info.pstates[i];
        if (ps.pstate_id != 0) continue;
        out.available = true;
        out.editable = ((info.is_editable & 1u) != 0 && (ps.is_editable & 1u) != 0);
        for (uint32_t c = 0; c < nc; ++c) {
            const auto& clk = ps.clocks[c];
            if (clk.domain_id == nvapi_abi::kClockDomainCore) {
                out.core_offset_mhz = clk.freq_delta_khz.value / 1000;
                if (clk.freq_delta_khz.min_val < clk.freq_delta_khz.max_val) {
                    out.core_min_mhz = clk.freq_delta_khz.min_val / 1000;
                    out.core_max_mhz = clk.freq_delta_khz.max_val / 1000;
                }
            } else if (clk.domain_id == nvapi_abi::kClockDomainMemory) {
                out.mem_offset_mhz = clk.freq_delta_khz.value / 1000;
                if (clk.freq_delta_khz.min_val < clk.freq_delta_khz.max_val) {
                    out.mem_min_mhz = clk.freq_delta_khz.min_val / 1000;
                    out.mem_max_mhz = clk.freq_delta_khz.max_val / 1000;
                }
            }
        }
        break;
    }
    return out;
}

NvApiController::~NvApiController() {
    Unload();
}

void NvApiController::Unload() {
    if (initialized_ && query_interface_) {
        auto fn_unload = ResolveNvFn<FnNvApiUnload>(query_interface_, nvapi_abi::kFnUnload);
        if (fn_unload) fn_unload();
    }
    initialized_ = false;
    init_failed_ = false;
    query_interface_ = nullptr;
    if (dll_) {
        FreeLibrary(static_cast<HMODULE>(dll_));
        dll_ = nullptr;
    }
}

void NvApiController::UnloadIfLoaded() {
    if (initialized_ || dll_) {
        Unload();
    }
}

bool NvApiController::EnsureInit(std::wstring& err) {
    if (initialized_) return true;
    if (init_failed_) {
        err = L"NVIDIA NVAPI is not available on this system.";
        return false;
    }

    HMODULE mod = LoadLibraryExW(L"nvapi64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!mod) {
        init_failed_ = true;
        err = L"nvapi64.dll not found (no NVIDIA driver installed).";
        return false;
    }

    void* qi = reinterpret_cast<void*>(GetProcAddress(mod, "nvapi_QueryInterface"));
    if (!qi) {
        FreeLibrary(mod);
        init_failed_ = true;
        err = L"nvapi_QueryInterface missing in nvapi64.dll.";
        return false;
    }

    auto fn_init = ResolveNvFn<FnNvApiInit>(qi, nvapi_abi::kFnInitialize);
    if (!fn_init || fn_init() != 0) {
        FreeLibrary(mod);
        // Do not permanently latch init_failed_ when nvapi64.dll exists so transient
        // driver reload / MUX transitions recover on the next call.
        err = L"NvAPI_Initialize failed.";
        return false;
    }

    dll_ = mod;
    query_interface_ = qi;
    initialized_ = true;
    return true;
}

bool NvApiController::GetPrimaryGpuHandle(void*& out_gpu, std::wstring& err) {
    out_gpu = nullptr;
    if (!EnsureInit(err)) return false;

    auto fn_enum = ResolveNvFn<FnEnumPhysicalGpus>(query_interface_, nvapi_abi::kFnEnumPhysicalGpus);
    if (!fn_enum) {
        err = L"NvAPI_EnumPhysicalGPUs unavailable.";
        return false;
    }

    void* handles[64]{};
    uint32_t count = 0;
    int rc = fn_enum(handles, &count);
    if (rc != 0 || count == 0 || !handles[0]) {
        err = L"No active NVIDIA physical GPU found (NVAPI rc=" + std::to_wstring(rc) + L").";
        return false;
    }
    out_gpu = handles[0];
    return true;
}

bool NvApiController::GetMaxFrameRate(uint32_t& out_fps, std::wstring& err) {
    AutoUnloadGuard auto_unload{this};

    out_fps = 0;
    if (!EnsureInit(err)) return false;

    auto fn_create = ResolveNvFn<FnDrsCreateSession>(query_interface_, nvapi_abi::kFnDrsCreateSession);
    auto fn_destroy = ResolveNvFn<FnDrsDestroySession>(query_interface_, nvapi_abi::kFnDrsDestroySession);
    auto fn_load = ResolveNvFn<FnDrsLoadSettings>(query_interface_, nvapi_abi::kFnDrsLoadSettings);
    auto fn_base = ResolveNvFn<FnDrsGetBaseProfile>(query_interface_, nvapi_abi::kFnDrsGetBaseProfile);
    auto fn_get = ResolveNvFn<FnDrsGetSetting>(query_interface_, nvapi_abi::kFnDrsGetSetting);
    if (!fn_create || !fn_destroy || !fn_load || !fn_base || !fn_get) {
        err = L"NVAPI DRS entry points unavailable.";
        return false;
    }

    void* session = nullptr;
    int rc = fn_create(&session);
    if (rc != 0 || !session) {
        err = L"NvAPI_DRS_CreateSession failed (rc=" + std::to_wstring(rc) + L").";
        return false;
    }

    bool ok = false;
    if (fn_load(session) == 0) {
        void* profile = nullptr;
        if (fn_base(session, &profile) == 0 && profile) {
            auto setting = std::make_unique<nvapi_abi::NvDrsSetting>();
            std::memset(setting.get(), 0, sizeof(nvapi_abi::NvDrsSetting));
            setting->version = nvapi_abi::kDrsSettingVersion;
            int grc = fn_get(session, profile, nvapi_abi::kDrsFrlFpsSettingId, setting.get());
            if (grc == 0) {
                out_fps = setting->current_u32;
                ok = true;
            } else if (grc == -160) {
                // NVAPI_SETTING_NOT_FOUND: global Max Frame Rate is Off (0).
                out_fps = 0;
                ok = true;
            } else {
                err = L"NvAPI_DRS_GetSetting failed (rc=" + std::to_wstring(grc) + L").";
            }
        } else {
            err = L"NvAPI_DRS_GetBaseProfile failed.";
        }
    } else {
        err = L"NvAPI_DRS_LoadSettings failed.";
    }

    fn_destroy(session);
    return ok;
}

bool NvApiController::SetMaxFrameRate(uint32_t fps, std::wstring& err) {
    AutoUnloadGuard auto_unload{this};

    if (!IsValidMaxFrameRate(fps)) {
        err = L"Max frame rate must be 0 (Off) or 20..1000 FPS.";
        return false;
    }
    if (!EnsureInit(err)) return false;

    auto fn_create = ResolveNvFn<FnDrsCreateSession>(query_interface_, nvapi_abi::kFnDrsCreateSession);
    auto fn_destroy = ResolveNvFn<FnDrsDestroySession>(query_interface_, nvapi_abi::kFnDrsDestroySession);
    auto fn_load = ResolveNvFn<FnDrsLoadSettings>(query_interface_, nvapi_abi::kFnDrsLoadSettings);
    auto fn_save = ResolveNvFn<FnDrsSaveSettings>(query_interface_, nvapi_abi::kFnDrsSaveSettings);
    auto fn_base = ResolveNvFn<FnDrsGetBaseProfile>(query_interface_, nvapi_abi::kFnDrsGetBaseProfile);
    auto fn_get = ResolveNvFn<FnDrsGetSetting>(query_interface_, nvapi_abi::kFnDrsGetSetting);
    auto fn_set = ResolveNvFn<FnDrsSetSetting>(query_interface_, nvapi_abi::kFnDrsSetSetting);
    if (!fn_create || !fn_destroy || !fn_load || !fn_save || !fn_base || !fn_get || !fn_set) {
        err = L"NVAPI DRS entry points unavailable.";
        return false;
    }

    void* session = nullptr;
    int rc = fn_create(&session);
    if (rc != 0 || !session) {
        err = L"NvAPI_DRS_CreateSession failed (rc=" + std::to_wstring(rc) + L").";
        return false;
    }

    bool ok = false;
    if (fn_load(session) == 0) {
        void* profile = nullptr;
        if (fn_base(session, &profile) == 0 && profile) {
            auto setting = std::make_unique<nvapi_abi::NvDrsSetting>();
            std::memset(setting.get(), 0, sizeof(nvapi_abi::NvDrsSetting));
            setting->version = nvapi_abi::kDrsSettingVersion;
            uint32_t cur = 0;
            int grc = fn_get(session, profile, nvapi_abi::kDrsFrlFpsSettingId, setting.get());
            const bool have_cur = (grc == 0 || grc == -160);
            if (grc == 0) {
                cur = setting->current_u32;
            }
            if (have_cur && cur == fps) {
                ok = true;
            } else {
                std::memset(setting.get(), 0, sizeof(nvapi_abi::NvDrsSetting));
                setting->version = nvapi_abi::kDrsSettingVersion;
                setting->setting_id = nvapi_abi::kDrsFrlFpsSettingId;
                setting->setting_type = 0;  // NVDRS_DWORD_TYPE
                setting->current_u32 = fps;
                int src = fn_set(session, profile, setting.get());
                if (src == 0) {
                    int svrc = fn_save(session);
                    if (svrc == 0) {
                        ok = true;
                    } else {
                        err = L"NvAPI_DRS_SaveSettings failed (rc=" + std::to_wstring(svrc) + L").";
                    }
                } else {
                    err = L"NvAPI_DRS_SetSetting failed (rc=" + std::to_wstring(src) + L").";
                }
            }
        } else {
            err = L"NvAPI_DRS_GetBaseProfile failed.";
        }
    } else {
        err = L"NvAPI_DRS_LoadSettings failed.";
    }

    fn_destroy(session);
    return ok;
}

bool NvApiController::GetClockOffsetsWithHandle(void* gpu, NvGpuClockInfo& out_info, std::wstring& err) {
    out_info = NvGpuClockInfo{};
    auto fn_get = ResolveNvFn<FnGpuGetPstates20>(query_interface_, nvapi_abi::kFnGpuGetPstates20);
    if (!fn_get) {
        err = L"NvAPI_GPU_GetPstates20 unavailable.";
        return false;
    }

    auto p20 = std::make_unique<nvapi_abi::NvPstates20InfoV2>();
    std::memset(p20.get(), 0, sizeof(nvapi_abi::NvPstates20InfoV2));
    p20->version = nvapi_abi::kPstates20VersionV2;

    int rc = fn_get(gpu, p20.get());
    if (rc != 0) {
        err = L"NvAPI_GPU_GetPstates20 failed (rc=" + std::to_wstring(rc) + L").";
        return false;
    }

    out_info = ParsePstates20ClockInfo(*p20);
    if (!out_info.available) {
        err = L"GPU P-State 0 clock table not reported.";
        return false;
    }
    return true;
}

bool NvApiController::GetClockOffsets(NvGpuClockInfo& out_info, std::wstring& err) {
    AutoUnloadGuard auto_unload{this};

    out_info = NvGpuClockInfo{};
    void* gpu = nullptr;
    if (!GetPrimaryGpuHandle(gpu, err)) return false;
    return GetClockOffsetsWithHandle(gpu, out_info, err);
}

bool NvApiController::SetClockOffsets(int core_mhz, int mem_mhz, std::wstring& err) {
    AutoUnloadGuard auto_unload{this};

    void* gpu = nullptr;
    if (!GetPrimaryGpuHandle(gpu, err)) return false;

    auto fn_set = ResolveNvFn<FnGpuSetPstates20>(query_interface_, nvapi_abi::kFnGpuSetPstates20);
    if (!fn_set) {
        err = L"NvAPI_GPU_SetPstates20 unavailable.";
        return false;
    }

    // Clamp to hardware-reported bounds when readable, else safe defaults.
    NvGpuClockInfo cur{};
    std::wstring qerr;
    const bool have_cur = GetClockOffsetsWithHandle(gpu, cur, qerr) && cur.available;
    if (have_cur) {
        SanitizeGpuClockOffsets(core_mhz, mem_mhz,
                                cur.core_min_mhz, cur.core_max_mhz,
                                cur.mem_min_mhz, cur.mem_max_mhz);
    } else {
        SanitizeGpuClockOffsets(core_mhz, mem_mhz);
    }

    auto p_core = std::make_unique<nvapi_abi::NvPstates20InfoV2>(
        BuildPstates20OffsetPayload(nvapi_abi::kClockDomainCore, core_mhz));
    int rc_core = fn_set(gpu, p_core.get());
    if (rc_core != 0) {
        err = L"NvAPI_GPU_SetPstates20 (Core) failed (rc=" + std::to_wstring(rc_core) +
              L"; requires Administrator privileges).";
        return false;
    }

    auto p_mem = std::make_unique<nvapi_abi::NvPstates20InfoV2>(
        BuildPstates20OffsetPayload(nvapi_abi::kClockDomainMemory, mem_mhz));
    int rc_mem = fn_set(gpu, p_mem.get());
    if (rc_mem != 0) {
        // Attempt rollback of Core offset so partial failure does not leave GPU silently overclocked.
        bool rolled_back = false;
        if (have_cur && cur.core_offset_mhz != core_mhz) {
            auto p_rb = std::make_unique<nvapi_abi::NvPstates20InfoV2>(
                BuildPstates20OffsetPayload(nvapi_abi::kClockDomainCore, cur.core_offset_mhz));
            rolled_back = (fn_set(gpu, p_rb.get()) == 0);
        }
        err = L"NvAPI_GPU_SetPstates20 (Memory) failed (rc=" + std::to_wstring(rc_mem) +
              (rolled_back ? L"; Core offset rolled back)." : L").");
        return false;
    }
    return true;
}

}  // namespace badomen
