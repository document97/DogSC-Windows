#pragma once

#include <QSize>
#include <QtGlobal>

#include <memory>

namespace dogsc {

// Zero-copy cross-device DXGI shared texture handle for preview frames.
// Producer (VideoReader on its MF DXGI D3D11 device) writes into a 3-slot
// D3D11_RESOURCE_MISC_SHARED B8G8R8A8_UNORM texture ring and publishes a
// SharedGpuFrame whose `owner` keeps the producer texture and device alive
// until all consumer references drop. Consumer (D3D11ImagePipeline) opens
// `sharedHandle` via OpenSharedResource on matching adapter LUID and copies
// GPU-to-GPU without CPU staging readback or PCIe round-trips.
struct SharedGpuFrame {
    void *sharedHandle = nullptr; // HANDLE from IDXGIResource::GetSharedHandle()
    quint64 adapterLuid = 0;      // packed LUID (LowPart | (HighPart << 32))
    quint64 surfaceId = 0;        // unique monotonic id per producer texture slot
    quint64 frameSerial = 0;      // monotonic write serial
    QSize size;
    std::shared_ptr<void> owner;  // keeps producer ID3D11Texture2D + device alive

    bool isValid() const {
        return sharedHandle != nullptr && size.isValid() && owner != nullptr;
    }
};

} // namespace dogsc
