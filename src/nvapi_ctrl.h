#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace badomen {

// Exact ABI-verified NVAPI structures (matched against NVIDIA nvapi64.dll & HP NvidiaApi/NvidiaOC).
namespace nvapi_abi {
constexpr uint32_t kFnInitialize = 0x0150E828u;
constexpr uint32_t kFnUnload = 0xD22BDD7Eu;
constexpr uint32_t kFnEnumPhysicalGpus = 0xE5AC921Fu;
constexpr uint32_t kFnGpuGetPstates20 = 0x6FF81213u;
constexpr uint32_t kFnGpuSetPstates20 = 0x0F4DAE6Bu;
constexpr uint32_t kFnDrsCreateSession = 0x0694D52Eu;
constexpr uint32_t kFnDrsDestroySession = 0xDAD9CFF8u;
constexpr uint32_t kFnDrsLoadSettings = 0x375DBD6Bu;
constexpr uint32_t kFnDrsSaveSettings = 0xFCBC7E14u;
constexpr uint32_t kFnDrsGetBaseProfile = 0xDA8466A0u;
constexpr uint32_t kFnDrsGetSetting = 0x73BF8338u;
constexpr uint32_t kFnDrsSetSetting = 0x577DD202u;

constexpr uint32_t kDrsFrlFpsSettingId = 0x10835002u;  // NVIDIA Control Panel "Max Frame Rate"
constexpr uint32_t kClockDomainCore = 0u;              // NVAPI_GPU_PUBLIC_CLOCK_GRAPHICS
constexpr uint32_t kClockDomainMemory = 4u;            // NVAPI_GPU_PUBLIC_CLOCK_MEMORY

constexpr uint32_t kDrsSettingVersion = 0x00013020u;
constexpr uint32_t kPstates20VersionV2 = 0x00021CF8u;

struct NvDrsSetting {
    uint32_t version;
    uint16_t setting_name[2048];
    uint32_t setting_id;
    uint32_t setting_type;
    uint32_t setting_location;
    uint32_t is_current_predefined;
    uint32_t is_predefined_valid;
    uint8_t predefined_value[0x1004];
    uint32_t current_u32;
    uint8_t current_pad[0x1000];
};
static_assert(sizeof(NvDrsSetting) == 0x3020, "NvDrsSetting size mismatch");
static_assert(offsetof(NvDrsSetting, setting_id) == 0x1004, "NvDrsSetting::setting_id offset mismatch");
static_assert(offsetof(NvDrsSetting, current_u32) == 0x201C, "NvDrsSetting::current_u32 offset mismatch");

struct NvPstate20ParamDelta {
    int32_t value;
    int32_t min_val;
    int32_t max_val;
};

struct NvPstate20ClockEntry {
    uint32_t domain_id;
    uint32_t type_id;
    uint32_t is_editable;
    NvPstate20ParamDelta freq_delta_khz;
    uint32_t data[5];
};

struct NvPstate20BaseVoltEntry {
    uint32_t domain_id;
    uint32_t is_editable;
    uint32_t volt_uv;
    NvPstate20ParamDelta volt_delta_uv;
};

struct NvPstate20Entry {
    uint32_t pstate_id;
    uint32_t is_editable;
    NvPstate20ClockEntry clocks[8];
    NvPstate20BaseVoltEntry base_voltages[4];
};

struct NvPstate20Overvolt {
    uint32_t num_voltages;
    NvPstate20BaseVoltEntry voltages[4];
};

struct NvPstates20InfoV2 {
    uint32_t version;
    uint32_t is_editable;
    uint32_t num_pstates;
    uint32_t num_clocks;
    uint32_t num_base_voltages;
    NvPstate20Entry pstates[16];
    NvPstate20Overvolt ov;
};
static_assert(sizeof(NvPstates20InfoV2) == 0x1CF8, "NvPstates20InfoV2 size mismatch");
static_assert(offsetof(NvPstates20InfoV2, pstates) == 0x14, "NvPstates20InfoV2::pstates offset mismatch");
static_assert(offsetof(NvPstates20InfoV2, pstates) + offsetof(NvPstate20Entry, clocks) +
                  offsetof(NvPstate20ClockEntry, domain_id) == 0x1C,
              "domain_id offset mismatch");
static_assert(offsetof(NvPstates20InfoV2, pstates) + offsetof(NvPstate20Entry, clocks) +
                  offsetof(NvPstate20ClockEntry, freq_delta_khz) == 0x28,
              "freq_delta_khz offset mismatch");
}  // namespace nvapi_abi

struct NvGpuClockInfo {
    bool available = false;
    bool editable = false;
    int core_offset_mhz = 0;
    int core_min_mhz = -200;
    int core_max_mhz = 250;
    int mem_offset_mhz = 0;
    int mem_min_mhz = -500;
    int mem_max_mhz = 1000;
};

struct GpuTuningConfig {
    bool eco_fps_cap_enabled = false;
    uint32_t saved_pre_eco_fps = 0;
    bool eco_fps_cap_active = false;
    int core_offset_mhz = 0;
    int mem_offset_mhz = 0;

    bool operator==(const GpuTuningConfig&) const = default;
};

// Pure helpers (unit-tested without NVIDIA hardware).
bool IsValidMaxFrameRate(uint32_t fps);
uint32_t ComputeEcoTargetFps(uint32_t prior_fps);
void SanitizeGpuClockOffsets(
    int& core_mhz,
    int& mem_mhz,
    int core_min_mhz = -200,
    int core_max_mhz = 250,
    int mem_min_mhz = -500,
    int mem_max_mhz = 1000);
nvapi_abi::NvPstates20InfoV2 BuildPstates20OffsetPayload(uint32_t domain_id, int offset_mhz);
NvGpuClockInfo ParsePstates20ClockInfo(const nvapi_abi::NvPstates20InfoV2& info);

// Lazy-loaded dynamic nvapi64.dll controller (zero external libs, zero kernel drivers,
// zero RAM overhead when unused).
class NvApiController {
public:
    NvApiController() = default;
    ~NvApiController();

    NvApiController(const NvApiController&) = delete;
    NvApiController& operator=(const NvApiController&) = delete;

    // Reads / writes NVIDIA Control Panel Global Max Frame Rate (0 = Off, 20..1000 FPS).
    bool GetMaxFrameRate(uint32_t& out_fps, std::wstring& err);
    bool SetMaxFrameRate(uint32_t fps, std::wstring& err);

    // Reads / writes P-State 0 Core & Memory clock offsets (MHz).
    bool GetClockOffsets(NvGpuClockInfo& out_info, std::wstring& err);
    bool SetClockOffsets(int core_mhz, int mem_mhz, std::wstring& err);

    void Unload();

private:
    struct AutoUnloadGuard {
        explicit AutoUnloadGuard(NvApiController* s) : self(s) {}
        ~AutoUnloadGuard() {
            if (self) self->UnloadIfLoaded();
        }
        AutoUnloadGuard(const AutoUnloadGuard&) = delete;
        AutoUnloadGuard& operator=(const AutoUnloadGuard&) = delete;
        NvApiController* self = nullptr;
    };

    bool EnsureInit(std::wstring& err);
    bool GetPrimaryGpuHandle(void*& out_gpu, std::wstring& err);
    bool GetClockOffsetsWithHandle(void* gpu, NvGpuClockInfo& out_info, std::wstring& err);
    void UnloadIfLoaded();

    void* dll_ = nullptr;
    void* query_interface_ = nullptr;
    bool initialized_ = false;
    bool init_failed_ = false;
};

}  // namespace badomen
