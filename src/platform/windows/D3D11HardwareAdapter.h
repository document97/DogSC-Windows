#pragma once
#include <QString>
#include <QVector>
#include <codecapi.h>
#include <d3d11_4.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mfidl.h>
#include <optional>
#include <strmif.h>
#include <windows.h>
#include <winrt/base.h>

namespace dogsc {

enum class HardwareVideoWorkload {
    // Prefer the adapter driving `preferredMonitor` when it supports D3D11 video
    // and hardware encoding (avoids cross-GPU PCIe copies on hybrid laptops).
    capture,
    // Prefer a real hardware GPU supporting D3D11 DXVA decode + VideoProcessor.
    decode,
    // Prefer a real hardware GPU with hardware encoder for `requiredEncoderSubtype`
    // (on hybrid laptops, prefers discrete / higher-VRAM GPU for heavy export).
    encode,
};

struct HardwareAdapterInfo {
    QString description;
    UINT vendorId = 0;
    UINT deviceId = 0;
    LUID luid{};
    quint64 dedicatedVideoMemory = 0;
    bool hasDisplayOutput = false;
    bool ownsTargetMonitor = false;
    bool hasHardwareEncoder = false;
};

struct HardwareDeviceRequest {
    HardwareVideoWorkload workload = HardwareVideoWorkload::decode;
    HMONITOR preferredMonitor = nullptr;
    std::optional<GUID> requiredEncoderSubtype;
};

struct HardwareVideoDevice {
    winrt::com_ptr<ID3D11Device> device;
    winrt::com_ptr<ID3D11DeviceContext> context;
    winrt::com_ptr<ID3D11VideoDevice> videoDevice;
    winrt::com_ptr<ID3D11VideoContext> videoContext;
    DXGI_ADAPTER_DESC1 adapterDesc{};
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_11_0;
    bool matchedPreferredMonitor = false;
    bool hasHardwareEncoder = false;
};

struct CodecApiTuning {
    bool preferPeakConstrainedVbr = false;
    UINT32 meanBitrate = 0;
    UINT32 maxBitrate = 0;
    UINT32 gopSize = 0;
    bool disableBFrames = true;
    bool realTime = false;
    bool lowLatency = false;
    std::optional<UINT32> qualityVsSpeed;
};

// Enumerates non-software DXGI hardware adapters (filtering out WARP / Microsoft
// Basic Render Driver). Optionally marks ownership of `preferredMonitor` and
// whether a hardware MF encoder MFT exists for `encoderSubtype`.
QVector<HardwareAdapterInfo>
enumerateHardwareAdapters(HMONITOR preferredMonitor = nullptr,
                          std::optional<GUID> encoderSubtype = std::nullopt);

// Returns true when Windows Media Foundation registers at least one hardware
// video encoder MFT for `subtype` bound to `adapterLuid` (or any hardware MFT
// when `allowAdapterAgnostic` is true and no LUID-tagged MFT is registered).
bool hasHardwareVideoEncoder(LUID adapterLuid, const GUID &subtype,
                             bool allowAdapterAgnostic = true);

// Creates a D3D11 hardware device with explicit 11.1 -> 11.0 feature level
// negotiation, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
// multithread protection, and verified ID3D11VideoDevice/ID3D11VideoContext.
// Returns std::nullopt on headless machines with no hardware video GPU.
std::optional<HardwareVideoDevice> createHardwareVideoDevice(const HardwareDeviceRequest &request);

// Applies encoder parameters individually via ICodecAPI (best-effort per knob)
// before BeginWriting(), avoiding all-or-nothing rejection across NVIDIA NVENC,
// Intel Quick Sync, AMD AMF, and Microsoft DX12 encoder MFTs.
void applyCodecApiTuning(ICodecAPI *codecApi, const CodecApiTuning &tuning);

} // namespace dogsc
