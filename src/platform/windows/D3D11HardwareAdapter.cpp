#include "D3D11HardwareAdapter.h"
#include <algorithm>
#include <mftransform.h>
#include <vector>

namespace dogsc {
namespace {
using winrt::com_ptr;

constexpr UINT kVendorNvidia = 0x10DE;
constexpr UINT kVendorAmd = 0x1002;
constexpr UINT kVendorIntel = 0x8086;
constexpr UINT kVendorMicrosoft = 0x1414;
constexpr UINT kDeviceBasicRender = 0x008C;

bool isKnownGpuVendor(UINT vendorId) {
    return vendorId == kVendorNvidia || vendorId == kVendorAmd || vendorId == kVendorIntel;
}

bool isSoftwareAdapter(const DXGI_ADAPTER_DESC1 &desc) {
    if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
        return true;
    if (desc.VendorId == kVendorMicrosoft && desc.DeviceId == kDeviceBasicRender)
        return true;
    return false;
}

bool adapterOwnsMonitor(IDXGIAdapter1 *adapter, HMONITOR monitor, bool &hasAnyOutput) {
    hasAnyOutput = false;
    if (!adapter)
        return false;
    bool owns = false;
    for (UINT i = 0;; ++i) {
        com_ptr<IDXGIOutput> output;
        if (adapter->EnumOutputs(i, output.put()) == DXGI_ERROR_NOT_FOUND)
            break;
        if (!output)
            continue;
        hasAnyOutput = true;
        if (monitor) {
            DXGI_OUTPUT_DESC desc{};
            if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == monitor)
                owns = true;
        }
    }
    return owns;
}

bool queryHardwareEncoderMft(const GUID &subtype, const LUID *luid) {
    const bool mfStarted = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    struct MfGuard {
        bool started;
        ~MfGuard() {
            if (started)
                MFShutdown();
        }
    } guard{mfStarted};
    if (!mfStarted)
        return false;

    MFT_REGISTER_TYPE_INFO outputInfo{MFMediaType_Video, subtype};
    com_ptr<IMFAttributes> filter;
    if (luid) {
        if (SUCCEEDED(MFCreateAttributes(filter.put(), 1))) {
            filter->SetBlob(MFT_ENUM_ADAPTER_LUID, reinterpret_cast<const UINT8 *>(luid),
                            sizeof(LUID));
        }
    }
    IMFActivate **activates = nullptr;
    UINT32 count = 0;
    const HRESULT hr = MFTEnum2(MFT_CATEGORY_VIDEO_ENCODER,
                                MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, nullptr,
                                &outputInfo, filter.get(), &activates, &count);
    if (FAILED(hr))
        return false;
    const bool found = count > 0;
    if (activates) {
        for (UINT32 i = 0; i < count; ++i)
            if (activates[i])
                activates[i]->Release();
        CoTaskMemFree(activates);
    }
    return found;
}

struct CandidateAdapter {
    com_ptr<IDXGIAdapter1> adapter;
    DXGI_ADAPTER_DESC1 desc{};
    bool hasDisplayOutput = false;
    bool ownsTargetMonitor = false;
    bool hasLuidEncoder = false;
    bool hasAnyHardwareEncoder = false;
    UINT index = 0;
};

std::vector<CandidateAdapter> collectCandidates(HMONITOR preferredMonitor,
                                                const std::optional<GUID> &encoderSubtype) {
    std::vector<CandidateAdapter> result;
    com_ptr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.put()))) || !factory)
        return result;

    const bool anyHwEncoder =
        encoderSubtype ? queryHardwareEncoderMft(*encoderSubtype, nullptr) : false;

    for (UINT i = 0;; ++i) {
        com_ptr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(i, adapter.put()) == DXGI_ERROR_NOT_FOUND)
            break;
        if (!adapter)
            continue;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)) || isSoftwareAdapter(desc))
            continue;
        CandidateAdapter entry;
        entry.adapter = std::move(adapter);
        entry.desc = desc;
        entry.ownsTargetMonitor =
            adapterOwnsMonitor(entry.adapter.get(), preferredMonitor, entry.hasDisplayOutput);
        if (encoderSubtype) {
            entry.hasLuidEncoder = queryHardwareEncoderMft(*encoderSubtype, &desc.AdapterLuid);
        }
        entry.index = i;
        result.push_back(std::move(entry));
    }
    if (encoderSubtype && anyHwEncoder) {
        const bool anyLuidMatch = std::any_of(
            result.begin(), result.end(), [](const CandidateAdapter &c) { return c.hasLuidEncoder; });
        if (!anyLuidMatch) {
            // Only fall back to adapter-agnostic encoder credit on legacy drivers that
            // do not report MFT_ENUM_ADAPTER_LUID on any adapter.
            for (auto &entry : result) {
                if (isKnownGpuVendor(entry.desc.VendorId))
                    entry.hasAnyHardwareEncoder = true;
            }
        }
    }
    return result;
}

int scoreCandidate(const CandidateAdapter &c, const HardwareDeviceRequest &req) {
    int score = 0;
    if (isKnownGpuVendor(c.desc.VendorId))
        score += 1000;

    switch (req.workload) {
    case HardwareVideoWorkload::capture:
        // Zero cross-GPU PCIe copy on Optimus / AMD Switchable / multi-GPU rigs.
        if (c.ownsTargetMonitor)
            score += 4000;
        if (req.requiredEncoderSubtype) {
            if (c.hasLuidEncoder)
                score += 6000;
            else if (c.hasAnyHardwareEncoder)
                score += 2000;
        }
        if (c.hasDisplayOutput)
            score += 500;
        break;

    case HardwareVideoWorkload::encode:
        if (req.requiredEncoderSubtype) {
            if (c.hasLuidEncoder)
                score += 6000;
            else if (c.hasAnyHardwareEncoder)
                score += 2500;
        }
        // Prefer discrete / higher-VRAM GPU on hybrid laptops for heavy export encoding.
        // An iGPU / UMA APU owning the laptop display should not outscore a discrete GPU.
        if (c.desc.DedicatedVideoMemory >= (4ULL << 30) ||
            (c.desc.DedicatedVideoMemory >= (1ULL << 30) &&
             c.desc.DedicatedVideoMemory > c.desc.SharedSystemMemory)) {
            score += 1500;
        } else if (c.desc.DedicatedVideoMemory >= (1ULL << 30)) {
            score += 500;
        }
        if (c.ownsTargetMonitor)
            score += 20;
        break;

    case HardwareVideoWorkload::decode:
        if (c.ownsTargetMonitor)
            score += 1500;
        if (c.hasDisplayOutput)
            score += 1000;
        if (c.desc.DedicatedVideoMemory >= (1ULL << 30))
            score += 500;
        break;
    }

    // Mild tie-breaker favoring more dedicated VRAM (capped so it never overrides tiers).
    const int vramGb = int(std::min<quint64>(c.desc.DedicatedVideoMemory >> 30, 64));
    score += vramGb * 10;
    return score;
}

bool setCodecUint32(ICodecAPI *api, const GUID &param, UINT32 value) {
    VARIANT v{};
    v.vt = VT_UI4;
    v.ulVal = value;
    return SUCCEEDED(api->SetValue(&param, &v));
}

bool setCodecBool(ICodecAPI *api, const GUID &param, bool value) {
    VARIANT v{};
    v.vt = VT_BOOL;
    v.boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
    if (SUCCEEDED(api->SetValue(&param, &v)))
        return true;
    // Some legacy vendor MFTs accept VT_UI4 instead of VT_BOOL.
    return setCodecUint32(api, param, value ? 1u : 0u);
}

} // namespace

QVector<HardwareAdapterInfo> enumerateHardwareAdapters(HMONITOR preferredMonitor,
                                                       std::optional<GUID> encoderSubtype) {
    QVector<HardwareAdapterInfo> result;
    for (const auto &c : collectCandidates(preferredMonitor, encoderSubtype)) {
        HardwareAdapterInfo info;
        info.description = QString::fromWCharArray(c.desc.Description).trimmed();
        info.vendorId = c.desc.VendorId;
        info.deviceId = c.desc.DeviceId;
        info.luid = c.desc.AdapterLuid;
        info.dedicatedVideoMemory = quint64(c.desc.DedicatedVideoMemory);
        info.hasDisplayOutput = c.hasDisplayOutput;
        info.ownsTargetMonitor = c.ownsTargetMonitor;
        info.hasHardwareEncoder = c.hasLuidEncoder || c.hasAnyHardwareEncoder;
        result.push_back(std::move(info));
    }
    return result;
}

bool hasHardwareVideoEncoder(LUID adapterLuid, const GUID &subtype, bool allowAdapterAgnostic) {
    if (queryHardwareEncoderMft(subtype, &adapterLuid))
        return true;
    return allowAdapterAgnostic && queryHardwareEncoderMft(subtype, nullptr);
}

std::optional<HardwareVideoDevice> createHardwareVideoDevice(const HardwareDeviceRequest &request) {
    auto candidates = collectCandidates(request.preferredMonitor, request.requiredEncoderSubtype);
    std::stable_sort(candidates.begin(), candidates.end(),
                     [&](const CandidateAdapter &a, const CandidateAdapter &b) {
                         const int sa = scoreCandidate(a, request);
                         const int sb = scoreCandidate(b, request);
                         if (sa != sb)
                             return sa > sb;
                         return a.index < b.index;
                     });

    // Explicitly request 11.1 first (passing nullptr caps D3D11 at 11.0 and
    // hides 11.1 NV12 / VideoContext1 capabilities on NVIDIA, Intel, and AMD).
    static constexpr D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
    };
    constexpr UINT flags =
        D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;

    for (const auto &c : candidates) {
        HardwareVideoDevice out;
        // Must use D3D_DRIVER_TYPE_UNKNOWN when supplying an explicit IDXGIAdapter.
        const HRESULT hr = D3D11CreateDevice(
            c.adapter.get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, levels,
            UINT(std::size(levels)), D3D11_SDK_VERSION, out.device.put(), &out.featureLevel,
            out.context.put());
        if (FAILED(hr) || !out.device || !out.context)
            continue;
        out.videoDevice = out.device.try_as<ID3D11VideoDevice>();
        out.videoContext = out.context.try_as<ID3D11VideoContext>();
        if (!out.videoDevice || !out.videoContext)
            continue;
        if (auto mt = out.device.try_as<ID3D11Multithread>())
            mt->SetMultithreadProtected(TRUE);
        out.adapterDesc = c.desc;
        out.matchedPreferredMonitor = c.ownsTargetMonitor;
        out.hasHardwareEncoder = c.hasLuidEncoder || c.hasAnyHardwareEncoder;
        return out;
    }
    return std::nullopt;
}

void applyCodecApiTuning(ICodecAPI *codecApi, const CodecApiTuning &tuning) {
    if (!codecApi)
        return;

    // Rate control mode (best-effort fallback between PeakConstrainedVBR and UnconstrainedVBR).
    const UINT32 primaryRc = tuning.preferPeakConstrainedVbr
                                 ? UINT32(eAVEncCommonRateControlMode_PeakConstrainedVBR)
                                 : UINT32(eAVEncCommonRateControlMode_UnconstrainedVBR);
    const UINT32 secondaryRc = tuning.preferPeakConstrainedVbr
                                   ? UINT32(eAVEncCommonRateControlMode_UnconstrainedVBR)
                                   : UINT32(eAVEncCommonRateControlMode_PeakConstrainedVBR);
    if (!setCodecUint32(codecApi, CODECAPI_AVEncCommonRateControlMode, primaryRc))
        setCodecUint32(codecApi, CODECAPI_AVEncCommonRateControlMode, secondaryRc);

    if (tuning.meanBitrate > 0)
        setCodecUint32(codecApi, CODECAPI_AVEncCommonMeanBitRate, tuning.meanBitrate);
    if (tuning.maxBitrate > 0)
        setCodecUint32(codecApi, CODECAPI_AVEncCommonMaxBitRate, tuning.maxBitrate);
    if (tuning.gopSize > 0)
        setCodecUint32(codecApi, CODECAPI_AVEncMPVGOPSize, tuning.gopSize);
    if (tuning.disableBFrames)
        setCodecUint32(codecApi, CODECAPI_AVEncMPVDefaultBPictureCount, 0);
    if (tuning.realTime)
        setCodecBool(codecApi, CODECAPI_AVEncCommonRealTime, true);
    if (tuning.lowLatency)
        setCodecBool(codecApi, CODECAPI_AVLowLatencyMode, true);
    if (tuning.qualityVsSpeed)
        setCodecUint32(codecApi, CODECAPI_AVEncCommonQualityVsSpeed, *tuning.qualityVsSpeed);
}

} // namespace dogsc
