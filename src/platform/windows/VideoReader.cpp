// Windows adapter for serial AVAssetReader frame selection semantics.
#include "VideoReader.h"
#include "D3D11HardwareAdapter.h"
#include "MfByteStreamUtil.h"
#include "core/IsoMediaTracks.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QRect>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <d3d11_4.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <limits>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <windows.h>
#include <winrt/base.h>
namespace dogsc {
using winrt::check_hresult;
using winrt::com_ptr;
namespace {
constexpr DWORD videoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
constexpr DWORD allStreams = static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS);
constexpr DWORD mediaSource = static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE);
std::atomic<quint64> g_nextSharedSurfaceId{1};
std::atomic<quint64> g_nextSharedFrameSerial{1};

QSize computeScaledOutputSize(QSize sourceSize, QSize maxSize) {
    if (!sourceSize.isValid() || !maxSize.isValid() || maxSize.width() <= 0 || maxSize.height() <= 0)
        return sourceSize;
    if (sourceSize.width() <= maxSize.width() && sourceSize.height() <= maxSize.height())
        return sourceSize;
    const double scale = std::min(double(maxSize.width()) / double(sourceSize.width()),
                                  double(maxSize.height()) / double(sourceSize.height()));
    int w = std::max(2, int(std::floor(sourceSize.width() * scale)));
    int h = std::max(2, int(std::floor(sourceSize.height() * scale)));
    if (w > 2 && (w & 1))
        --w;
    if (h > 2 && (h & 1))
        --h;
    return QSize(w, h);
}

DXGI_COLOR_SPACE_TYPE resolveStreamDxgiColorSpace(UINT32 primaries, UINT32 transfer, UINT32 matrix,
                                                  UINT32 range) {
    const bool fullRange = (range == MFNominalRange_0_255);
    if (transfer == MFVideoTransFunc_2084)
        return DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_LEFT_P2020;
    if (transfer == MFVideoTransFunc_HLG)
        return fullRange ? DXGI_COLOR_SPACE_YCBCR_FULL_GHLG_TOPLEFT_P2020
                         : DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020;
    const bool isBt2020 = (primaries == MFVideoPrimaries_BT2020 ||
                           matrix == MFVideoTransferMatrix_BT2020_10 ||
                           matrix == MFVideoTransferMatrix_BT2020_12);
    if (isBt2020)
        return fullRange ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P2020
                         : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P2020;
    if (matrix == MFVideoTransferMatrix_BT601)
        return fullRange ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601
                         : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601;
    return fullRange ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709
                     : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709;
}

quint64 queryAdapterLuid(ID3D11Device *device) {
    if (!device)
        return 0;
    com_ptr<IDXGIDevice> dxgiDevice;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(dxgiDevice.put()))) || !dxgiDevice)
        return 0;
    com_ptr<IDXGIAdapter> adapter;
    if (FAILED(dxgiDevice->GetAdapter(adapter.put())) || !adapter)
        return 0;
    DXGI_ADAPTER_DESC desc{};
    if (FAILED(adapter->GetDesc(&desc)))
        return 0;
    return (quint64(static_cast<quint32>(desc.AdapterLuid.HighPart)) << 32) |
           quint64(static_cast<quint32>(desc.AdapterLuid.LowPart));
}

// Deterministic HLSL GPU converter for NV12 (8-bit) and P010 (10-bit) DXVA surfaces.
// Replaces driver-dependent ID3D11VideoProcessor HDR/P010 paths that can drop chroma
// (green frames) or misapply PQ/HLG tone mapping on 4K/8K/16K streams.
class GpuYuvShaderConverter {
public:
    struct alignas(16) Params {
        float uvOffset[2];
        float uvScale[2];
        float yMin;
        float yInvSpan;
        float cMid;
        float cInvSpan;
        int colorMatrix;    // 0 = BT.601, 1 = BT.709, 2 = BT.2020
        int transferFunc;   // 0 = SDR, 1 = ST.2084 PQ, 2 = HLG
        int primaries;      // 0 = BT.709/601, 1 = BT.2020
        int hdrPassthrough; // 0 = SDR sRGB output, 1 = linear scRGB (1.0 = 80 nits, unclamped)
    };

    void reset() {
        m_device = nullptr;
        m_vs = nullptr;
        m_ps = nullptr;
        m_sampler = nullptr;
        m_cb = nullptr;
        m_blend = nullptr;
        m_raster = nullptr;
        m_depth = nullptr;
        m_copyTex = nullptr;
        m_srvY = nullptr;
        m_srvUV = nullptr;
        m_copySize = {};
        m_copyFormat = DXGI_FORMAT_UNKNOWN;
        m_initFailed = false;
    }

    bool lastUsedDirectSrv() const { return m_lastDirectSrv; }

    bool convert(ID3D11Device *device, ID3D11DeviceContext *ctx, ID3D11Texture2D *srcTex,
                 UINT srcSubresource, const D3D11_TEXTURE2D_DESC &srcDesc, QRect sourceRect,
                 ID3D11RenderTargetView *dstRtv, QSize dstSize,
                 DXGI_COLOR_SPACE_TYPE colorSpace, bool hdrPassthrough = false,
                 bool forceCopyBarrier = false) {
        if (!device || !ctx || !srcTex || !dstRtv || dstSize.isEmpty())
            return false;
        if (srcDesc.Format != DXGI_FORMAT_NV12 && srcDesc.Format != DXGI_FORMAT_P010)
            return false;
        if (m_device.get() != device)
            reset();
        if (m_initFailed)
            return false;
        if (!m_vs && !initPipeline(device)) {
            m_initFailed = true;
            return false;
        }
        com_ptr<ID3D11ShaderResourceView> srvY, srvUV;
        if (!ensureSourceSrvs(device, ctx, srcTex, srcSubresource, srcDesc, srvY, srvUV,
                              forceCopyBarrier))
            return false;

        Params p{};
        const float texW = float(std::max<UINT>(1, srcDesc.Width));
        const float texH = float(std::max<UINT>(1, srcDesc.Height));
        p.uvOffset[0] = float(sourceRect.left()) / texW;
        p.uvOffset[1] = float(sourceRect.top()) / texH;
        p.uvScale[0] = float(sourceRect.width()) / texW;
        p.uvScale[1] = float(sourceRect.height()) / texH;

        const bool isP010 = (srcDesc.Format == DXGI_FORMAT_P010);
        const bool fullRange = (colorSpace == DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601 ||
                                colorSpace == DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709 ||
                                colorSpace == DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P2020 ||
                                colorSpace == DXGI_COLOR_SPACE_YCBCR_FULL_GHLG_TOPLEFT_P2020);
        if (isP010) {
            p.cMid = 32768.0f / 65535.0f;
            if (fullRange) {
                p.yMin = 0.0f;
                p.yInvSpan = 65535.0f / 65472.0f;
                p.cInvSpan = 65535.0f / 65472.0f;
            } else {
                p.yMin = 4096.0f / 65535.0f;
                p.yInvSpan = 65535.0f / 56064.0f;
                p.cInvSpan = 65535.0f / 57344.0f;
            }
        } else {
            p.cMid = 128.0f / 255.0f;
            if (fullRange) {
                p.yMin = 0.0f;
                p.yInvSpan = 1.0f;
                p.cInvSpan = 1.0f;
            } else {
                p.yMin = 16.0f / 255.0f;
                p.yInvSpan = 255.0f / 219.0f;
                p.cInvSpan = 255.0f / 224.0f;
            }
        }

        if (colorSpace == DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_LEFT_P2020 ||
            colorSpace == DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_TOPLEFT_P2020) {
            p.colorMatrix = 2;
            p.transferFunc = 1;
            p.primaries = 1;
        } else if (colorSpace == DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020 ||
                   colorSpace == DXGI_COLOR_SPACE_YCBCR_FULL_GHLG_TOPLEFT_P2020) {
            p.colorMatrix = 2;
            p.transferFunc = 2;
            p.primaries = 1;
        } else if (colorSpace == DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P2020 ||
                   colorSpace == DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P2020) {
            p.colorMatrix = 2;
            p.transferFunc = 0;
            p.primaries = 1;
        } else if (colorSpace == DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601 ||
                   colorSpace == DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601) {
            p.colorMatrix = 0;
            p.transferFunc = 0;
            p.primaries = 0;
        } else {
            p.colorMatrix = 1;
            p.transferFunc = 0;
            p.primaries = 0;
        }
        p.hdrPassthrough = hdrPassthrough ? 1 : 0;

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(m_cb.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
            return false;
        std::memcpy(mapped.pData, &p, sizeof(p));
        ctx->Unmap(m_cb.get(), 0);

        D3D11_VIEWPORT vp{};
        vp.Width = float(dstSize.width());
        vp.Height = float(dstSize.height());
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;

        ID3D11RenderTargetView *rtvs[1] = {dstRtv};
        ID3D11ShaderResourceView *srvs[2] = {srvY.get(), srvUV.get()};
        ID3D11SamplerState *samplers[1] = {m_sampler.get()};
        ID3D11Buffer *cbs[1] = {m_cb.get()};

        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(m_vs.get(), nullptr, 0);
        ctx->PSSetShader(m_ps.get(), nullptr, 0);
        ctx->PSSetConstantBuffers(0, 1, cbs);
        ctx->PSSetShaderResources(0, 2, srvs);
        ctx->PSSetSamplers(0, 1, samplers);
        ctx->RSSetState(m_raster.get());
        ctx->RSSetViewports(1, &vp);
        ctx->OMSetBlendState(m_blend.get(), nullptr, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(m_depth.get(), 0);
        ctx->OMSetRenderTargets(1, rtvs, nullptr);
        ctx->Draw(3, 0);

        ID3D11ShaderResourceView *nullSrvs[2] = {nullptr, nullptr};
        ID3D11RenderTargetView *nullRtvs[1] = {nullptr};
        ctx->PSSetShaderResources(0, 2, nullSrvs);
        ctx->OMSetRenderTargets(1, nullRtvs, nullptr);
        return true;
    }

private:
    bool initPipeline(ID3D11Device *device) {
        static constexpr const char *kVsSource = R"HLSL(
struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};
VSOut main(uint id : SV_VertexID) {
    VSOut o;
    float2 p = float2((id << 1) & 2, id & 2);
    o.uv = p;
    o.pos = float4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);
    return o;
}
)HLSL";

        static constexpr const char *kPsSource = R"HLSL(
Texture2DArray<float>  texY  : register(t0);
Texture2DArray<float2> texUV : register(t1);
SamplerState           samp  : register(s0);

cbuffer Params : register(b0) {
    float2 uvOffset;
    float2 uvScale;
    float  yMin;
    float  yInvSpan;
    float  cMid;
    float  cInvSpan;
    int    colorMatrix;
    int    transferFunc;
    int    primaries;
    int    hdrPassthrough;
};

float3 pqToNits(float3 v) {
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    float3 p = pow(max(v, 0.0), 1.0 / m2);
    float3 num = max(p - c1, 0.0);
    float3 den = max(c2 - c3 * p, 1e-6);
    return pow(num / den, 1.0 / m1) * 10000.0;
}

float3 hlgToNits(float3 v) {
    const float a = 0.17883277;
    const float b = 0.28466892;
    const float c = 0.55991073;
    float3 lo = (v * v) / 3.0;
    float3 hi = (exp((v - c) / a) + b) / 12.0;
    float3 scene = (v <= 0.5) ? lo : hi;
    float ys = max(dot(scene, float3(0.2627, 0.6780, 0.0593)), 1e-6);
    return scene * pow(ys, 0.2) * 1000.0;
}

float3 bt2020ToBt709Unclamped(float3 c) {
    float3 outC;
    outC.r =  1.6604910 * c.r - 0.5876411 * c.g - 0.0728499 * c.b;
    outC.g = -0.1245505 * c.r + 1.1328999 * c.g - 0.0083494 * c.b;
    outC.b = -0.0181508 * c.r - 0.1005789 * c.g + 1.1187297 * c.b;
    return outC;
}

float3 bt2020ToBt709GamutMap(float3 c2020) {
    // Constant-luminance soft gamut mapping: preserves exact hue and avoids neon clipping.
    float3 c709 = bt2020ToBt709Unclamped(c2020);
    float luma = max(dot(c709, float3(0.2126, 0.7152, 0.0722)), 0.0);
    float minCh = min(c709.r, min(c709.g, c709.b));
    if (minCh < 0.0 && luma > 1e-6) {
        float alpha = luma / (luma - minCh);
        c709 = lerp(float3(luma, luma, luma), c709, saturate(alpha));
    }
    return max(c709, 0.0);
}

float3 toneMapHdrNitsToSdr(float3 nits, int isBt2020) {
    // ITU-R BT.2408 reference white (203 nits) + Reinhard-Jodie hybrid roll-off:
    // neutral midtones without overexposure or neon saturation, matching VLC/mpv.
    float3 hdr = max(nits, 0.0) / 203.0;
    float3 lumaWeights = (isBt2020 != 0) ? float3(0.2627, 0.6780, 0.0593)
                                         : float3(0.2126, 0.7152, 0.0722);
    float luma = dot(hdr, lumaWeights);
    if (luma <= 1e-6)
        return float3(0.0, 0.0, 0.0);
    // Hybrid luma + per-channel Reinhard-Jodie curve for natural highlight desaturation.
    float3 tv = hdr / (1.0 + hdr);
    float3 mapped = lerp(hdr / (1.0 + luma), tv, tv);
    return saturate(mapped);
}

float3 linearToSrgb(float3 lin) {
    lin = saturate(lin);
    float3 lo = lin * 12.92;
    float3 hi = 1.055 * pow(max(lin, 1e-6), 1.0 / 2.4) - 0.055;
    return (lin <= 0.0031308) ? lo : hi;
}

float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    float2 sampleUv = uvOffset + uv * uvScale;
    float yRaw = texY.Sample(samp, float3(sampleUv, 0.0));
    float2 uvRaw = texUV.Sample(samp, float3(sampleUv, 0.0));
    float y  = (yRaw - yMin) * yInvSpan;
    float cb = (uvRaw.x - cMid) * cInvSpan;
    float cr = (uvRaw.y - cMid) * cInvSpan;

    float3 rgb;
    if (colorMatrix == 2) {
        rgb.r = y + 1.4746 * cr;
        rgb.g = y - 0.164553 * cb - 0.571353 * cr;
        rgb.b = y + 1.8814 * cb;
    } else if (colorMatrix == 0) {
        rgb.r = y + 1.402 * cr;
        rgb.g = y - 0.344136 * cb - 0.714136 * cr;
        rgb.b = y + 1.772 * cb;
    } else {
        rgb.r = y + 1.5748 * cr;
        rgb.g = y - 0.187324 * cb - 0.468124 * cr;
        rgb.b = y + 1.8556 * cb;
    }
    rgb = saturate(rgb);

    if (hdrPassthrough != 0) {
        // Native Windows scRGB linear output (1.0 = 80 nits, unclamped BT.2020 wide gamut).
        float3 scRgb;
        if (transferFunc == 1) {
            float3 nits = pqToNits(rgb);
            scRgb = (primaries == 1) ? bt2020ToBt709Unclamped(nits / 80.0) : (nits / 80.0);
        } else if (transferFunc == 2) {
            float3 nits = hlgToNits(rgb);
            scRgb = (primaries == 1) ? bt2020ToBt709Unclamped(nits / 80.0) : (nits / 80.0);
        } else {
            float3 lin = pow(max(rgb, 0.0), 2.2);
            scRgb = (primaries == 1) ? bt2020ToBt709Unclamped(lin) : lin;
        }
        return float4(scRgb, 1.0);
    }

    if (transferFunc == 1) {
        float3 mapped = toneMapHdrNitsToSdr(pqToNits(rgb), primaries);
        if (primaries == 1)
            mapped = bt2020ToBt709GamutMap(mapped);
        rgb = linearToSrgb(mapped);
    } else if (transferFunc == 2) {
        float3 mapped = toneMapHdrNitsToSdr(hlgToNits(rgb), primaries);
        if (primaries == 1)
            mapped = bt2020ToBt709GamutMap(mapped);
        rgb = linearToSrgb(mapped);
    } else if (primaries == 1) {
        float3 lin = pow(max(rgb, 0.0), 2.2);
        lin = bt2020ToBt709GamutMap(lin);
        rgb = linearToSrgb(lin);
    }
    return float4(saturate(rgb), 1.0);
}
)HLSL";

        com_ptr<ID3DBlob> vsBlob, psBlob;
        if (FAILED(D3DCompile(kVsSource, std::strlen(kVsSource), nullptr, nullptr, nullptr,
                              "main", "vs_5_0", 0, 0, vsBlob.put(), nullptr)) ||
            !vsBlob)
            return false;
        if (FAILED(D3DCompile(kPsSource, std::strlen(kPsSource), nullptr, nullptr, nullptr,
                              "main", "ps_5_0", 0, 0, psBlob.put(), nullptr)) ||
            !psBlob)
            return false;
        if (FAILED(device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(),
                                              nullptr, m_vs.put())))
            return false;
        if (FAILED(device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(),
                                             nullptr, m_ps.put())))
            return false;

        D3D11_SAMPLER_DESC sampDesc{};
        sampDesc.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampDesc.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(device->CreateSamplerState(&sampDesc, m_sampler.put())))
            return false;

        D3D11_BUFFER_DESC cbDesc{};
        cbDesc.ByteWidth = sizeof(Params);
        cbDesc.Usage = D3D11_USAGE_DYNAMIC;
        cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&cbDesc, nullptr, m_cb.put())))
            return false;

        D3D11_BLEND_DESC blendDesc{};
        blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(device->CreateBlendState(&blendDesc, m_blend.put())))
            return false;

        D3D11_RASTERIZER_DESC rastDesc{};
        rastDesc.FillMode = D3D11_FILL_SOLID;
        rastDesc.CullMode = D3D11_CULL_NONE;
        rastDesc.DepthClipEnable = FALSE;
        if (FAILED(device->CreateRasterizerState(&rastDesc, m_raster.put())))
            return false;

        D3D11_DEPTH_STENCIL_DESC depthDesc{};
        depthDesc.DepthEnable = FALSE;
        if (FAILED(device->CreateDepthStencilState(&depthDesc, m_depth.put())))
            return false;

        m_device.copy_from(device);
        return true;
    }

    bool ensureSourceSrvs(ID3D11Device *device, ID3D11DeviceContext *ctx,
                          ID3D11Texture2D *srcTex, UINT srcSubresource,
                          const D3D11_TEXTURE2D_DESC &srcDesc,
                          com_ptr<ID3D11ShaderResourceView> &outY,
                          com_ptr<ID3D11ShaderResourceView> &outUV,
                          bool forceCopyBarrier) {
        const bool isP010 = (srcDesc.Format == DXGI_FORMAT_P010);
        // Zero-copy fast path: bind Texture2DArray SRV directly to the DXVA decoder slice
        // when supported, avoiding a 99.5 MB/frame 8K P010 VRAM copy.
        // Right after a seek (forceCopyBarrier), copy through m_copyTex so D3D11 inserts
        // a strict Video-Decode -> 3D-Engine barrier and never reads an unready zero-YUV slice.
        if (!forceCopyBarrier && (srcDesc.BindFlags & D3D11_BIND_SHADER_RESOURCE)) {
            D3D11_SHADER_RESOURCE_VIEW_DESC yDesc{};
            yDesc.Format = isP010 ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
            yDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            yDesc.Texture2DArray.MipLevels = 1;
            yDesc.Texture2DArray.FirstArraySlice = srcSubresource;
            yDesc.Texture2DArray.ArraySize = 1;

            D3D11_SHADER_RESOURCE_VIEW_DESC uvDesc{};
            uvDesc.Format = isP010 ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;
            uvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            uvDesc.Texture2DArray.MipLevels = 1;
            uvDesc.Texture2DArray.FirstArraySlice = srcSubresource;
            uvDesc.Texture2DArray.ArraySize = 1;

            if (SUCCEEDED(device->CreateShaderResourceView(srcTex, &yDesc, outY.put())) && outY &&
                SUCCEEDED(device->CreateShaderResourceView(srcTex, &uvDesc, outUV.put())) && outUV) {
                m_lastDirectSrv = true;
                return true;
            }
            outY = nullptr;
            outUV = nullptr;
        }
        m_lastDirectSrv = false;

        const QSize sz(int(srcDesc.Width), int(srcDesc.Height));
        if (!m_copyTex || m_copySize != sz || m_copyFormat != srcDesc.Format) {
            m_srvY = nullptr;
            m_srvUV = nullptr;
            m_copyTex = nullptr;
            D3D11_TEXTURE2D_DESC copyDesc{};
            copyDesc.Width = srcDesc.Width;
            copyDesc.Height = srcDesc.Height;
            copyDesc.MipLevels = 1;
            copyDesc.ArraySize = 1;
            copyDesc.Format = srcDesc.Format;
            copyDesc.SampleDesc.Count = 1;
            copyDesc.Usage = D3D11_USAGE_DEFAULT;
            copyDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(device->CreateTexture2D(&copyDesc, nullptr, m_copyTex.put())) || !m_copyTex)
                return false;

            D3D11_SHADER_RESOURCE_VIEW_DESC yDesc{};
            yDesc.Format = isP010 ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
            yDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            yDesc.Texture2DArray.MipLevels = 1;
            yDesc.Texture2DArray.FirstArraySlice = 0;
            yDesc.Texture2DArray.ArraySize = 1;
            if (FAILED(device->CreateShaderResourceView(m_copyTex.get(), &yDesc, m_srvY.put())) ||
                !m_srvY) {
                m_copyTex = nullptr;
                return false;
            }

            D3D11_SHADER_RESOURCE_VIEW_DESC uvDesc{};
            uvDesc.Format = isP010 ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;
            uvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            uvDesc.Texture2DArray.MipLevels = 1;
            uvDesc.Texture2DArray.FirstArraySlice = 0;
            uvDesc.Texture2DArray.ArraySize = 1;
            if (FAILED(device->CreateShaderResourceView(m_copyTex.get(), &uvDesc, m_srvUV.put())) ||
                !m_srvUV) {
                m_srvY = nullptr;
                m_copyTex = nullptr;
                return false;
            }
            m_copySize = sz;
            m_copyFormat = srcDesc.Format;
        }
        ctx->CopySubresourceRegion(m_copyTex.get(), 0, 0, 0, 0, srcTex, srcSubresource, nullptr);
        outY = m_srvY;
        outUV = m_srvUV;
        return true;
    }

    com_ptr<ID3D11Device> m_device;
    com_ptr<ID3D11VertexShader> m_vs;
    com_ptr<ID3D11PixelShader> m_ps;
    com_ptr<ID3D11SamplerState> m_sampler;
    com_ptr<ID3D11Buffer> m_cb;
    com_ptr<ID3D11BlendState> m_blend;
    com_ptr<ID3D11RasterizerState> m_raster;
    com_ptr<ID3D11DepthStencilState> m_depth;
    com_ptr<ID3D11Texture2D> m_copyTex;
    com_ptr<ID3D11ShaderResourceView> m_srvY;
    com_ptr<ID3D11ShaderResourceView> m_srvUV;
    QSize m_copySize;
    DXGI_FORMAT m_copyFormat = DXGI_FORMAT_UNKNOWN;
    bool m_initFailed = false;
    bool m_lastDirectSrv = false;
};
} // namespace
struct VideoReader::State {
    struct Runtime {
        Runtime() {
            check_hresult(MFStartup(MF_VERSION));
        }
        ~Runtime() {
            MFShutdown();
        }
    } runtime;
    struct RawSample {
        com_ptr<IMFSample> sample;
        qint64 presentationTime100ns = 0;
        QSize size;
        QRect aperture;
        LONG stride = 0;
    };
    com_ptr<ID3D11Device> d3dDevice;
    com_ptr<ID3D11DeviceContext> d3dContext;
    com_ptr<ID3D11VideoDevice> videoDevice;
    com_ptr<ID3D11VideoContext> videoContext;
    com_ptr<ID3D11VideoProcessorEnumerator> vpEnum;
    com_ptr<ID3D11VideoProcessor> videoProc;
    struct SharedSlotOwner {
        com_ptr<ID3D11Device> device;
        com_ptr<ID3D11Texture2D> texture;
    };
    struct SharedSlot {
        com_ptr<ID3D11Texture2D> texture;
        com_ptr<IDXGIKeyedMutex> keyedMutex;
        com_ptr<ID3D11VideoProcessorOutputView> outputView;
        com_ptr<ID3D11RenderTargetView> rtv;
        HANDLE sharedHandle = nullptr;
        quint64 surfaceId = 0;
        std::shared_ptr<void> owner;
    };
    GpuYuvShaderConverter yuvShader;
    QSize vpInputSize;
    QRect vpSourceRect;
    QSize vpOutputSize;
    bool vpSharedMode = false;
    bool vpHdrFloat = false;
    UINT vpYuvMatrix = 1; // 1 = BT.709, 0 = BT.601
    UINT vpNominalRange = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
    DXGI_COLOR_SPACE_TYPE vpColorSpace = DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709;
    com_ptr<ID3D11Texture2D> vpCopySurface;
    QSize vpCopySize;
    DXGI_FORMAT vpCopyFormat = DXGI_FORMAT_UNKNOWN;
    com_ptr<ID3D11Texture2D> bgraTarget;
    com_ptr<ID3D11VideoProcessorOutputView> bgraOutputView;
    com_ptr<ID3D11RenderTargetView> bgraRtv;
    com_ptr<ID3D11Texture2D> staging;
    std::array<SharedSlot, 8> sharedSlots;
    bool sharedSlotsReady = false;
    bool sharedSlotsHdrFloat = false;
    size_t nextSharedSlot = 0;
    quint64 adapterLuid = 0;
    QSize maxOutputSize;
    bool sharedGpuOutputEnabled = false;
    com_ptr<IMFDXGIDeviceManager> dxgiManager;
    UINT dxgiResetToken = 0;
    HANDLE dxgiDeviceHandle = nullptr;
    bool hardwareDecode = false;

    com_ptr<IMFSourceReader> reader;
    QSize size;
    // Decoded buffers cover the coded size (H.264/HEVC rounds up to 16 lines);
    // only the display aperture is picture, as AVFoundation reports it.
    QRect aperture;
    std::optional<QSize> isoDisplaySize;
    UINT streamYuvMatrix = 1; // 1 = BT.709, 0 = BT.601
    UINT streamNominalRange = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
    DXGI_COLOR_SPACE_TYPE streamColorSpace = DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709;
    bool streamHasExplicitColorMeta = false;
    LONG stride = 0;
    qint64 duration = 0;
    // MPEG-4 sources report media-timeline stamps; callers use the movie
    // timeline AVFoundation reports (see IsoMediaTracks).
    qint64 mediaOffset = 0;
    std::optional<DecodedVideoFrame> current;
    std::optional<RawSample> currentRaw, nextRaw;
    double lastRequest = -1;
    bool exhausted = false;
    int postSeekSyncFrames = 0;
    std::function<bool()> interrupted;
    QElapsedTimer diagTimer;
    double diagReadMsAccum = 0.0;
    double diagMatMsAccum = 0.0;
    int diagReadCount = 0;
    int diagMatCount = 0;
    DXGI_FORMAT diagLastFmt = DXGI_FORMAT_UNKNOWN;
    bool diagLastShader = false;
    bool diagLastDirectSrv = false;
    bool diagLastShared = false;

    ~State() {
        releaseReaderAndDevice();
    }

    void releaseVideoProcessor() {
        for (auto &slot : sharedSlots) {
            slot.rtv = nullptr;
            slot.outputView = nullptr;
            slot.keyedMutex = nullptr;
            slot.texture = nullptr;
            slot.sharedHandle = nullptr;
            slot.surfaceId = 0;
            slot.owner.reset();
        }
        sharedSlotsReady = false;
        nextSharedSlot = 0;
        bgraRtv = nullptr;
        bgraOutputView = nullptr;
        bgraTarget = nullptr;
        staging = nullptr;
        vpCopySurface = nullptr;
        vpCopySize = {};
        vpCopyFormat = DXGI_FORMAT_UNKNOWN;
        videoProc = nullptr;
        vpEnum = nullptr;
        yuvShader.reset();
        vpInputSize = {};
        vpSourceRect = {};
        vpOutputSize = {};
        vpSharedMode = false;
    }

    void releaseReaderAndDevice() {
        nextRaw.reset();
        currentRaw.reset();
        current.reset();
        reader = nullptr;
        releaseVideoProcessor();
        if (dxgiManager && dxgiDeviceHandle) {
            dxgiManager->CloseDeviceHandle(dxgiDeviceHandle);
            dxgiDeviceHandle = nullptr;
        }
        dxgiManager = nullptr;
        videoContext = nullptr;
        videoDevice = nullptr;
        d3dContext = nullptr;
        d3dDevice = nullptr;
        hardwareDecode = false;
    }

    void checkInterruption() const {
        if (interrupted && interrupted())
            throw VideoReaderInterrupted();
    }

    static std::optional<QRect> readApertureFromType(IMFMediaType *type, QSize codedSize) {
        if (!type)
            return std::nullopt;
        MFVideoArea area{};
        for (const GUID &key : {MF_MT_MINIMUM_DISPLAY_APERTURE, MF_MT_GEOMETRIC_APERTURE}) {
            if (FAILED(type->GetBlob(key, reinterpret_cast<UINT8 *>(&area), sizeof(area), nullptr)))
                continue;
            const QRect candidate(area.OffsetX.value, area.OffsetY.value, int(area.Area.cx),
                                  int(area.Area.cy));
            if (!candidate.isEmpty() && QRect(QPoint(), codedSize).contains(candidate))
                return candidate;
        }
        return std::nullopt;
    }

    void updateType() {
        com_ptr<IMFMediaType> type;
        check_hresult(reader->GetCurrentMediaType(videoStream, type.put()));
        UINT32 width = 0, height = 0;
        check_hresult(MFGetAttributeSize(type.get(), MF_MT_FRAME_SIZE, &width, &height));
        if (width == 0 || height == 0 || width > 16384 || height > 16384)
            throw std::runtime_error("无效的视频帧尺寸");
        size = {static_cast<int>(width), static_cast<int>(height)};
        aperture = QRect(QPoint(), size);
        if (const auto fromCurrent = readApertureFromType(type.get(), size)) {
            aperture = *fromCurrent;
        } else {
            com_ptr<IMFMediaType> native;
            if (SUCCEEDED(reader->GetNativeMediaType(videoStream, 0, native.put()))) {
                if (const auto fromNative = readApertureFromType(native.get(), size)) {
                    aperture = *fromNative;
                } else {
                    UINT32 nw = 0, nh = 0;
                    if (SUCCEEDED(MFGetAttributeSize(native.get(), MF_MT_FRAME_SIZE, &nw, &nh)) &&
                        nw > 0 && nh > 0 && int(nw) <= size.width() && int(nh) <= size.height()) {
                        aperture = QRect(0, 0, int(nw), int(nh));
                    }
                }
            }
        }
        if (aperture == QRect(QPoint(), size) && isoDisplaySize &&
            isoDisplaySize->width() > 0 && isoDisplaySize->height() > 0 &&
            isoDisplaySize->width() <= size.width() && isoDisplaySize->height() <= size.height() &&
            size.width() - isoDisplaySize->width() < 32 &&
            size.height() - isoDisplaySize->height() < 32) {
            aperture = QRect(QPoint(), *isoDisplaySize);
        }
        // Read actual stream primaries, transfer function, YUV matrix & nominal range so
        // BT.709, BT.601, full-range, and 10-bit HDR (BT.2020 PQ / HLG) clips convert accurately.
        com_ptr<IMFMediaType> nativeType;
        (void)reader->GetNativeMediaType(videoStream, 0, nativeType.put());
        const auto queryColorAttr = [&](const GUID &key, UINT32 unknownVal) -> UINT32 {
            UINT32 value = unknownVal;
            if (FAILED(type->GetUINT32(key, &value)) || value == unknownVal) {
                if (nativeType)
                    nativeType->GetUINT32(key, &value);
            }
            return value;
        };
        const UINT32 primaries = queryColorAttr(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_Unknown);
        const UINT32 transfer = queryColorAttr(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_Unknown);
        const UINT32 matrix = queryColorAttr(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_Unknown);
        const UINT32 range = queryColorAttr(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_Unknown);
        streamHasExplicitColorMeta =
            (primaries != MFVideoPrimaries_Unknown || transfer != MFVideoTransFunc_Unknown);
        GUID currentSub{};
        (void)type->GetGUID(MF_MT_SUBTYPE, &currentSub);
        streamYuvMatrix = (matrix == MFVideoTransferMatrix_BT601) ? 0u : 1u;
        streamNominalRange = (range == MFNominalRange_0_255)
                                 ? D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255
                                 : D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        if (currentSub == MFVideoFormat_P010 && !streamHasExplicitColorMeta) {
            // 10-bit P010 streams whose container/MFT omitted VUI metadata default to HDR10.
            streamColorSpace = DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_LEFT_P2020;
        } else {
            streamColorSpace = resolveStreamDxgiColorSpace(primaries, transfer, matrix, range);
        }
        UINT32 encodedStride = 0;
        if (SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &encodedStride)))
            stride = static_cast<LONG>(encodedStride);
        else
            check_hresult(
                MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1, width, &stride));
    }

    std::optional<RawSample> readRaw() {
        if (exhausted)
            return std::nullopt;
        QElapsedTimer readTimer;
        readTimer.start();
        for (unsigned attempts = 0; attempts < 65536; ++attempts) {
            checkInterruption();
            DWORD stream = 0, flags = 0;
            LONGLONG timestamp = 0;
            com_ptr<IMFSample> sample;
            check_hresult(
                reader->ReadSample(videoStream, 0, &stream, &flags, &timestamp, sample.put()));
            if (flags & MF_SOURCE_READERF_ERROR)
                throw std::runtime_error("视频解码器报告错误");
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
                updateType();
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                exhausted = true;
            if (!sample) {
                if (exhausted)
                    return std::nullopt;
                continue;
            }
            diagReadMsAccum += double(readTimer.nsecsElapsed()) / 1e6;
            ++diagReadCount;
            return RawSample{std::move(sample), timestamp + mediaOffset, size, aperture, stride};
        }
        throw std::runtime_error("视频解码没有产生有效帧");
    }

    void ensureVideoProcessor(QSize inputSize, QRect sourceRect, bool wantHdrFloat = false) {
        const QSize outputSize = computeScaledOutputSize(sourceRect.size(), maxOutputSize);
        const bool wantShared = sharedGpuOutputEnabled;
        const bool ready = wantShared ? ((sharedSlotsReady && bgraTarget && bgraOutputView) ||
                                         (bgraTarget && bgraOutputView && staging))
                                      : (bgraTarget && bgraOutputView && staging);
        if (videoProc && vpInputSize == inputSize && vpSourceRect == sourceRect &&
            vpOutputSize == outputSize && vpSharedMode == wantShared &&
            vpHdrFloat == wantHdrFloat &&
            vpYuvMatrix == streamYuvMatrix && vpNominalRange == streamNominalRange &&
            vpColorSpace == streamColorSpace && ready)
            return;
        releaseVideoProcessor();
        adapterLuid = queryAdapterLuid(d3dDevice.get());
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{};
        content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        content.InputWidth = UINT(inputSize.width());
        content.InputHeight = UINT(inputSize.height());
        content.OutputWidth = UINT(outputSize.width());
        content.OutputHeight = UINT(outputSize.height());
        content.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        check_hresult(videoDevice->CreateVideoProcessorEnumerator(&content, vpEnum.put()));
        check_hresult(videoDevice->CreateVideoProcessor(vpEnum.get(), 0, videoProc.put()));

        if (auto vc1 = videoContext.try_as<ID3D11VideoContext1>()) {
            vc1->VideoProcessorSetStreamColorSpace1(videoProc.get(), 0, streamColorSpace);
            vc1->VideoProcessorSetOutputColorSpace1(videoProc.get(),
                                                    DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
        } else {
            D3D11_VIDEO_PROCESSOR_COLOR_SPACE yuv{};
            yuv.YCbCr_Matrix = streamYuvMatrix;
            yuv.Nominal_Range = streamNominalRange;
            D3D11_VIDEO_PROCESSOR_COLOR_SPACE rgb{};
            rgb.RGB_Range = 0; // Full-range desktop RGB
            videoContext->VideoProcessorSetStreamColorSpace(videoProc.get(), 0, &yuv);
            videoContext->VideoProcessorSetOutputColorSpace(videoProc.get(), &rgb);
        }
        videoContext->VideoProcessorSetStreamFrameFormat(videoProc.get(), 0,
                                                         D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        // Disable vendor driver auto-enhancement (Intel/AMD sharpening/contrast filters)
        // for pixel-accurate preview colors and lower GPU overhead.
        videoContext->VideoProcessorSetStreamAutoProcessingMode(videoProc.get(), 0, FALSE);
        const RECT srcRect{sourceRect.left(), sourceRect.top(), sourceRect.right() + 1,
                           sourceRect.bottom() + 1};
        const RECT dstRect{0, 0, outputSize.width(), outputSize.height()};
        videoContext->VideoProcessorSetStreamSourceRect(videoProc.get(), 0, TRUE, &srcRect);
        videoContext->VideoProcessorSetStreamDestRect(videoProc.get(), 0, TRUE, &dstRect);
        videoContext->VideoProcessorSetOutputTargetRect(videoProc.get(), TRUE, &dstRect);

        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC outDesc{};
        outDesc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;

        // Always render VideoProcessorBlt into a non-shared DEFAULT BGRA target first:
        // several GPU drivers produce green frames (zeroed UV chroma) when VideoProcessorBlt
        // converts 10-bit P010 HDR directly into a D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX surface.
        D3D11_TEXTURE2D_DESC rtDesc{};
        rtDesc.Width = UINT(outputSize.width());
        rtDesc.Height = UINT(outputSize.height());
        rtDesc.MipLevels = 1;
        rtDesc.ArraySize = 1;
        rtDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        rtDesc.SampleDesc.Count = 1;
        rtDesc.Usage = D3D11_USAGE_DEFAULT;
        rtDesc.BindFlags = D3D11_BIND_RENDER_TARGET;
        check_hresult(d3dDevice->CreateTexture2D(&rtDesc, nullptr, bgraTarget.put()));
        check_hresult(d3dDevice->CreateRenderTargetView(bgraTarget.get(), nullptr, bgraRtv.put()));
        check_hresult(videoDevice->CreateVideoProcessorOutputView(
            bgraTarget.get(), vpEnum.get(), &outDesc, bgraOutputView.put()));

        sharedSlotsHdrFloat = false;
        if (wantShared) {
            bool allOk = true;
            D3D11_TEXTURE2D_DESC shDesc = rtDesc;
            shDesc.Format = wantHdrFloat ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_B8G8R8A8_UNORM;
            shDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            shDesc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
            for (auto &slot : sharedSlots) {
                if (FAILED(d3dDevice->CreateTexture2D(&shDesc, nullptr, slot.texture.put())) ||
                    !slot.texture) {
                    allOk = false;
                    break;
                }
                if (FAILED(d3dDevice->CreateRenderTargetView(slot.texture.get(), nullptr,
                                                             slot.rtv.put())) ||
                    !slot.rtv) {
                    allOk = false;
                    break;
                }
                if (FAILED(slot.texture->QueryInterface(IID_PPV_ARGS(slot.keyedMutex.put()))) ||
                    !slot.keyedMutex) {
                    allOk = false;
                    break;
                }
                com_ptr<IDXGIResource> dxgiRes;
                HANDLE handle = nullptr;
                if (FAILED(slot.texture->QueryInterface(IID_PPV_ARGS(dxgiRes.put()))) || !dxgiRes ||
                    FAILED(dxgiRes->GetSharedHandle(&handle)) || !handle) {
                    allOk = false;
                    break;
                }
                slot.sharedHandle = handle;
                slot.surfaceId = g_nextSharedSurfaceId.fetch_add(1, std::memory_order_relaxed);
                auto keepAlive = std::make_shared<SharedSlotOwner>();
                keepAlive->device = d3dDevice;
                keepAlive->texture = slot.texture;
                slot.owner = std::move(keepAlive);
            }
            if (allOk) {
                sharedSlotsReady = true;
                sharedSlotsHdrFloat = wantHdrFloat;
                nextSharedSlot = 0;
            } else {
                for (auto &slot : sharedSlots) {
                    slot.rtv = nullptr;
                    slot.outputView = nullptr;
                    slot.keyedMutex = nullptr;
                    slot.texture = nullptr;
                    slot.sharedHandle = nullptr;
                    slot.surfaceId = 0;
                    slot.owner.reset();
                }
                sharedSlotsReady = false;
            }
        }

        if (!sharedSlotsReady) {
            D3D11_TEXTURE2D_DESC stDesc = rtDesc;
            stDesc.Usage = D3D11_USAGE_STAGING;
            stDesc.BindFlags = 0;
            stDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            check_hresult(d3dDevice->CreateTexture2D(&stDesc, nullptr, staging.put()));
        }

        vpInputSize = inputSize;
        vpSourceRect = sourceRect;
        vpOutputSize = outputSize;
        vpSharedMode = wantShared;
        vpHdrFloat = wantHdrFloat;
        vpYuvMatrix = streamYuvMatrix;
        vpNominalRange = streamNominalRange;
        vpColorSpace = streamColorSpace;
    }

    com_ptr<ID3D11VideoProcessorInputView> createInputView(ID3D11Texture2D *surface,
                                                           UINT subresource,
                                                           const D3D11_TEXTURE2D_DESC &desc) {
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC inDesc{};
        inDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        inDesc.Texture2D.MipSlice = 0;
        inDesc.Texture2D.ArraySlice = subresource;
        com_ptr<ID3D11VideoProcessorInputView> inView;
        HRESULT hr = videoDevice->CreateVideoProcessorInputView(surface, vpEnum.get(), &inDesc,
                                                                inView.put());
        if (SUCCEEDED(hr) && inView)
            return inView;

        // Some NVIDIA/Intel DXVA decoder drivers create D3D11_BIND_DECODER-only array
        // textures that reject direct VideoProcessorInputView creation. Copy the slice
        // into a compatible DEFAULT single-slice texture on GPU and retry.
        const QSize sz(int(desc.Width), int(desc.Height));
        if (!vpCopySurface || vpCopySize != sz || vpCopyFormat != desc.Format) {
            vpCopySurface = nullptr;
            D3D11_TEXTURE2D_DESC copyDesc{};
            copyDesc.Width = desc.Width;
            copyDesc.Height = desc.Height;
            copyDesc.MipLevels = 1;
            copyDesc.ArraySize = 1;
            copyDesc.Format = desc.Format;
            copyDesc.SampleDesc.Count = 1;
            copyDesc.Usage = D3D11_USAGE_DEFAULT;
            copyDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(d3dDevice->CreateTexture2D(&copyDesc, nullptr, vpCopySurface.put()))) {
                copyDesc.BindFlags = 0;
                check_hresult(d3dDevice->CreateTexture2D(&copyDesc, nullptr, vpCopySurface.put()));
            }
            vpCopySize = sz;
            vpCopyFormat = desc.Format;
        }
        d3dContext->CopySubresourceRegion(vpCopySurface.get(), 0, 0, 0, 0, surface, subresource,
                                          nullptr);
        inDesc.Texture2D.ArraySlice = 0;
        check_hresult(videoDevice->CreateVideoProcessorInputView(vpCopySurface.get(), vpEnum.get(),
                                                                 &inDesc, inView.put()));
        return inView;
    }

    DecodedVideoFrame materialize(const RawSample &raw) {
        // Fast path: DXVA hardware-decoded NV12 D3D11 surface -> GPU VideoProcessor NV12->BGRA
        // (preserving exact VFR timestamps without XVP frame-rate conversion).
        if (hardwareDecode && d3dDevice && d3dContext && videoDevice && videoContext &&
            dxgiManager && dxgiDeviceHandle) {
            com_ptr<IMFMediaBuffer> firstBuffer;
            if (SUCCEEDED(raw.sample->GetBufferByIndex(0, firstBuffer.put())) && firstBuffer) {
                if (auto dxgiBuf = firstBuffer.try_as<IMFDXGIBuffer>()) {
                    com_ptr<ID3D11Texture2D> surface;
                    UINT subresource = 0;
                    if (SUCCEEDED(dxgiBuf->GetResource(IID_PPV_ARGS(surface.put()))) && surface &&
                        SUCCEEDED(dxgiBuf->GetSubresourceIndex(&subresource))) {
                        com_ptr<ID3D11Device> lockedDevice;
                        HRESULT lockHr = dxgiManager->LockDevice(
                            dxgiDeviceHandle, IID_PPV_ARGS(lockedDevice.put()), TRUE);
                        if (lockHr == MF_E_DXGI_NEW_VIDEO_DEVICE) {
                            dxgiManager->CloseDeviceHandle(dxgiDeviceHandle);
                            dxgiDeviceHandle = nullptr;
                            if (SUCCEEDED(dxgiManager->OpenDeviceHandle(&dxgiDeviceHandle))) {
                                lockHr = dxgiManager->LockDevice(
                                    dxgiDeviceHandle, IID_PPV_ARGS(lockedDevice.put()), TRUE);
                            }
                        }
                        if (SUCCEEDED(lockHr)) {
                            struct UnlockDevice {
                                IMFDXGIDeviceManager *mgr;
                                HANDLE handle;
                                ~UnlockDevice() {
                                    mgr->UnlockDevice(handle, FALSE);
                                }
                            } unlockDevice{dxgiManager.get(), dxgiDeviceHandle};

                            if (lockedDevice && lockedDevice.get() != d3dDevice.get()) {
                                releaseVideoProcessor();
                                d3dDevice = lockedDevice;
                                d3dContext = nullptr;
                                d3dDevice->GetImmediateContext(d3dContext.put());
                                videoDevice = d3dDevice.try_as<ID3D11VideoDevice>();
                                videoContext = d3dContext ? d3dContext.try_as<ID3D11VideoContext>()
                                                          : nullptr;
                                if (!d3dContext || !videoDevice || !videoContext)
                                    throw std::runtime_error("硬件视频设备重置后不可用");
                            }

                            D3D11_TEXTURE2D_DESC desc{};
                            surface->GetDesc(&desc);
                            const int texW = static_cast<int>(desc.Width);
                            const int texH = static_cast<int>(desc.Height);
                            if (texW <= 0 || texH <= 0 || texW > 16384 || texH > 16384)
                                throw std::runtime_error("无效的硬件视频帧尺寸");
                            QRect copyRect = raw.aperture.intersected(QRect(0, 0, texW, texH));
                            if (copyRect.isEmpty())
                                copyRect = QRect(0, 0, texW, texH);

                            DXGI_COLOR_SPACE_TYPE effectiveColorSpace = streamColorSpace;
                            if (desc.Format == DXGI_FORMAT_P010 && !streamHasExplicitColorMeta)
                                effectiveColorSpace = DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_LEFT_P2020;

                            // Use deterministic HLSL shader for 10-bit P010 and HDR/BT.2020 streams
                            // (where VideoProcessor drivers drop chroma or mis-map PQ/HLG); keep
                            // fixed-function VideoProcessor for 8-bit SDR NV12 (zero 3D shader load).
                            const bool useShader =
                                (desc.Format == DXGI_FORMAT_P010 ||
                                 effectiveColorSpace == DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_LEFT_P2020 ||
                                 effectiveColorSpace == DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_TOPLEFT_P2020 ||
                                 effectiveColorSpace == DXGI_COLOR_SPACE_YCBCR_STUDIO_GHLG_TOPLEFT_P2020 ||
                                 effectiveColorSpace == DXGI_COLOR_SPACE_YCBCR_FULL_GHLG_TOPLEFT_P2020 ||
                                 effectiveColorSpace == DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P2020 ||
                                 effectiveColorSpace == DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P2020);
                            const bool wantHdrFloat =
                                sharedGpuOutputEnabled && useShader &&
                                (qgetenv("QSG_RHI_HDR").compare("scrgb", Qt::CaseInsensitive) == 0);
                            ensureVideoProcessor({texW, texH}, copyRect, wantHdrFloat);

                            auto convertToTarget = [&](ID3D11RenderTargetView *rtv,
                                                       ID3D11Texture2D *copyDst,
                                                       bool hdrFloatTarget) {
                                const bool forceBarrier = (postSeekSyncFrames > 0);
                                if (useShader && rtv &&
                                    yuvShader.convert(d3dDevice.get(), d3dContext.get(),
                                                      surface.get(), subresource, desc,
                                                      copyRect, rtv, vpOutputSize,
                                                      effectiveColorSpace, hdrFloatTarget,
                                                      forceBarrier)) {
                                    if (postSeekSyncFrames > 0)
                                        --postSeekSyncFrames;
                                    diagLastShader = true;
                                    diagLastDirectSrv = yuvShader.lastUsedDirectSrv();
                                    return;
                                }
                                if (postSeekSyncFrames > 0)
                                    --postSeekSyncFrames;
                                diagLastShader = false;
                                diagLastDirectSrv = false;
                                auto inView = createInputView(surface.get(), subresource, desc);
                                D3D11_VIDEO_PROCESSOR_STREAM stream{};
                                stream.Enable = TRUE;
                                stream.pInputSurface = inView.get();
                                check_hresult(videoContext->VideoProcessorBlt(
                                    videoProc.get(), bgraOutputView.get(), 0, 1, &stream));
                                if (copyDst && copyDst != bgraTarget.get() && !hdrFloatTarget)
                                    d3dContext->CopyResource(copyDst, bgraTarget.get());
                            };
                            diagLastFmt = desc.Format;
                            diagLastShared = sharedSlotsReady;

                            if (sharedSlotsReady) {
                                const size_t slotCount = sharedSlots.size();
                                for (size_t attempt = 0; attempt < slotCount; ++attempt) {
                                    const size_t idx = (nextSharedSlot + attempt) % slotCount;
                                    auto &slot = sharedSlots[idx];
                                    const DWORD waitMs = (attempt + 1 == slotCount) ? 100 : 10;
                                    const HRESULT acquireHr =
                                        slot.keyedMutex ? slot.keyedMutex->AcquireSync(0, waitMs)
                                                        : E_FAIL;
                                    if (acquireHr != S_OK)
                                        continue;
                                    nextSharedSlot = (idx + 1) % slotCount;
                                    struct KeyedMutexGuard {
                                        IDXGIKeyedMutex *mutex;
                                        ID3D11DeviceContext *ctx;
                                        ~KeyedMutexGuard() {
                                            if (ctx)
                                                ctx->Flush();
                                            if (mutex)
                                                mutex->ReleaseSync(0);
                                        }
                                    } guard{slot.keyedMutex.get(), d3dContext.get()};
                                    convertToTarget(slot.rtv.get(), slot.texture.get(),
                                                    sharedSlotsHdrFloat);
                                    d3dContext->Flush();
                                    guard.ctx = nullptr;
                                    slot.keyedMutex->ReleaseSync(0);
                                    guard.mutex = nullptr;
                                    SharedGpuFrame gpuFrame;
                                    gpuFrame.sharedHandle = slot.sharedHandle;
                                    gpuFrame.adapterLuid = adapterLuid;
                                    gpuFrame.surfaceId = slot.surfaceId;
                                    gpuFrame.frameSerial =
                                        g_nextSharedFrameSerial.fetch_add(1, std::memory_order_relaxed);
                                    gpuFrame.size = vpOutputSize;
                                    gpuFrame.owner = slot.owner;
                                    return DecodedVideoFrame{QImage{}, raw.presentationTime100ns,
                                                             std::move(gpuFrame)};
                                }
                                // All shared slots were momentarily busy: fall back to CPU readback
                                // for this single frame only, keeping sharedGpuOutputEnabled active.
                                if (!staging) {
                                    D3D11_TEXTURE2D_DESC stDesc{};
                                    bgraTarget->GetDesc(&stDesc);
                                    stDesc.Usage = D3D11_USAGE_STAGING;
                                    stDesc.BindFlags = 0;
                                    stDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                                    check_hresult(d3dDevice->CreateTexture2D(&stDesc, nullptr, staging.put()));
                                }
                            }

                            convertToTarget(bgraRtv.get(), bgraTarget.get(), false);
                            d3dContext->CopyResource(staging.get(), bgraTarget.get());

                            D3D11_MAPPED_SUBRESOURCE mapped{};
                            check_hresult(d3dContext->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
                            struct Unmap {
                                ID3D11DeviceContext *ctx;
                                ID3D11Texture2D *tex;
                                ~Unmap() {
                                    ctx->Unmap(tex, 0);
                                }
                            } unmap{d3dContext.get(), staging.get()};

                            QImage image(vpOutputSize, QImage::Format_RGB32);
                            if (image.isNull())
                                throw std::runtime_error("无法分配解码帧");
                            const size_t rowBytes = size_t(vpOutputSize.width()) * 4;
                            const BYTE *srcBase = static_cast<const BYTE *>(mapped.pData);
                            for (int y = 0; y < vpOutputSize.height(); ++y)
                                std::memcpy(image.scanLine(y), srcBase + size_t(y) * mapped.RowPitch,
                                            rowBytes);
                            return DecodedVideoFrame{std::move(image), raw.presentationTime100ns, std::nullopt};
                        }
                    }
                }
            }
            // Never fall through to the RGB32 CPU path when hardwareDecode is active:
            // NV12/P010 samples would be misinterpreted as 4-byte/pixel RGB32.
            throw std::runtime_error("硬件解码帧无法映射到 DXVA 表面");
        }

        // Software / CPU RGB32 buffer fallback.
        com_ptr<IMFMediaBuffer> buffer;
        check_hresult(raw.sample->ConvertToContiguousBuffer(buffer.put()));
        QRect copyRect = raw.aperture.intersected(QRect(QPoint(), raw.size));
        if (copyRect.isEmpty())
            copyRect = QRect(QPoint(), raw.size);
        QImage image(copyRect.size(), QImage::Format_RGB32);
        if (image.isNull())
            throw std::runtime_error("无法分配解码帧");
        const size_t rowBytes = size_t(copyRect.width()) * 4;
        auto twoD = buffer.try_as<IMF2DBuffer>();
        if (twoD) {
            BYTE *top = nullptr;
            LONG pitch = 0;
            check_hresult(twoD->Lock2D(&top, &pitch));
            struct Unlock {
                IMF2DBuffer *b;
                ~Unlock() {
                    b->Unlock2D();
                }
            } unlock{twoD.get()};
            if (std::abs(qint64(pitch)) < qint64(raw.size.width()) * 4)
                throw std::runtime_error("无效的视频帧行跨度");
            for (int y = 0; y < copyRect.height(); ++y) {
                const BYTE *srcRow =
                    top + qint64(copyRect.top() + y) * pitch + qint64(copyRect.left()) * 4;
                std::memcpy(image.scanLine(y), srcRow, rowBytes);
            }
        } else {
            BYTE *bytes = nullptr;
            DWORD length = 0;
            check_hresult(buffer->Lock(&bytes, nullptr, &length));
            struct Unlock {
                IMFMediaBuffer *b;
                ~Unlock() {
                    b->Unlock();
                }
            } unlock{buffer.get()};
            const qint64 pitch = std::abs(qint64(raw.stride));
            if (pitch < qint64(raw.size.width()) * 4 ||
                pitch * (raw.size.height() - 1) + qint64(raw.size.width()) * 4 > length)
                throw std::runtime_error("视频帧缓冲区不完整");
            const BYTE *top = raw.stride < 0 ? bytes + pitch * (raw.size.height() - 1) : bytes;
            for (int y = 0; y < copyRect.height(); ++y) {
                const BYTE *srcRow =
                    top + qint64(copyRect.top() + y) * raw.stride + qint64(copyRect.left()) * 4;
                std::memcpy(image.scanLine(y), srcRow, rowBytes);
            }
        }
        const QSize outSize = computeScaledOutputSize(image.size(), maxOutputSize);
        if (outSize.isValid() && outSize != image.size())
            image = image.scaled(outSize, Qt::IgnoreAspectRatio, Qt::FastTransformation);
        return DecodedVideoFrame{std::move(image), raw.presentationTime100ns, std::nullopt};
    }

    std::optional<DecodedVideoFrame> ensureCurrent() {
        if (current)
            return current;
        if (currentRaw) {
            current = materialize(*currentRaw);
            // Release DXVA surface back to Media Foundation pool immediately after readback.
            currentRaw.reset();
            return current;
        }
        return std::nullopt;
    }

    void seek(qint64 time) {
        current.reset();
        currentRaw.reset();
        nextRaw.reset();
        // Flush any queued DXVA decoder frames / stale DPB state before repositioning.
        (void)reader->Flush(videoStream);
        PROPVARIANT position{};
        position.vt = VT_I8;
        position.hVal.QuadPart = std::max(time - mediaOffset, qint64(0));
        check_hresult(reader->SetCurrentPosition(GUID_NULL, position));
        exhausted = false;
        postSeekSyncFrames = 2;
        nextRaw = readRaw();
        // Skip explicitly non-clean-point (corrupted Open-GOP reference) frames right after seek.
        for (int guard = 0; guard < 8 && nextRaw && nextRaw->sample; ++guard) {
            UINT32 cleanPoint = 1;
            if (SUCCEEDED(nextRaw->sample->GetUINT32(MFSampleExtension_CleanPoint, &cleanPoint)) &&
                cleanPoint == 0) {
                auto candidate = readRaw();
                if (!candidate)
                    break;
                nextRaw = std::move(candidate);
                continue;
            }
            break;
        }
    }
};
VideoReader::VideoReader(const QString &path) : m_state(std::make_unique<State>()) {
    auto &s = *m_state;
    std::optional<double> isoEndSeconds;
    if (const auto tracks = readIsoMovieTracks(path))
        for (const auto &track : *tracks)
            if (track.kind == IsoMediaTrack::Kind::video) {
                s.mediaOffset = std::llround(track.mediaToMovieOffset * 1e7);
                if (track.timeRange)
                    isoEndSeconds = track.timeRange->end();
                if (track.displayedWidth && track.displayedHeight)
                    s.isoDisplaySize = QSize(int(std::llround(*track.displayedWidth)),
                                             int(std::llround(*track.displayedHeight)));
                break;
            }

    auto initReader = [&](bool enableHardware) -> HRESULT {
        s.releaseReaderAndDevice();
        com_ptr<IMFAttributes> attributes;
        HRESULT hr = MFCreateAttributes(attributes.put(), enableHardware ? 3 : 1);
        if (FAILED(hr))
            return hr;
        if (enableHardware) {
            auto hw = createHardwareVideoDevice({HardwareVideoWorkload::decode});
            if (!hw)
                return DXGI_ERROR_UNSUPPORTED;
            s.d3dDevice = std::move(hw->device);
            s.d3dContext = std::move(hw->context);
            s.videoDevice = std::move(hw->videoDevice);
            s.videoContext = std::move(hw->videoContext);
            hr = MFCreateDXGIDeviceManager(&s.dxgiResetToken, s.dxgiManager.put());
            if (FAILED(hr))
                return hr;
            hr = s.dxgiManager->ResetDevice(s.d3dDevice.get(), s.dxgiResetToken);
            if (FAILED(hr))
                return hr;
            hr = s.dxgiManager->OpenDeviceHandle(&s.dxgiDeviceHandle);
            if (FAILED(hr))
                return hr;
            hr = attributes->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, s.dxgiManager.get());
            if (FAILED(hr))
                return hr;
            hr = attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
            if (FAILED(hr))
                return hr;
        } else {
            hr = attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
            if (FAILED(hr))
                return hr;
        }
        com_ptr<IMFSourceReader> candidate;
        hr = openMfSourceReader(path, attributes.get(), candidate.put());
        if (FAILED(hr))
            return hr;
        hr = candidate->SetStreamSelection(allStreams, FALSE);
        if (FAILED(hr))
            return hr;
        hr = candidate->SetStreamSelection(videoStream, TRUE);
        if (FAILED(hr))
            return hr;
        com_ptr<IMFMediaType> type;
        hr = MFCreateMediaType(type.put());
        if (FAILED(hr))
            return hr;
        type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        // Hardware path decodes directly to NV12 (or P010 first for 10-bit HDR HEVC/AV1)
        // DXVA surfaces; our D3D11 VideoProcessor handles YUV/HDR->BGRA + crop on GPU.
        bool preferP010 = false;
        if (enableHardware) {
            com_ptr<IMFMediaType> native;
            if (SUCCEEDED(candidate->GetNativeMediaType(videoStream, 0, native.put()))) {
                UINT32 transfer = MFVideoTransFunc_Unknown;
                UINT32 primaries = MFVideoPrimaries_Unknown;
                native->GetUINT32(MF_MT_TRANSFER_FUNCTION, &transfer);
                native->GetUINT32(MF_MT_VIDEO_PRIMARIES, &primaries);
                GUID nativeSub{};
                native->GetGUID(MF_MT_SUBTYPE, &nativeSub);
                if (transfer == MFVideoTransFunc_2084 || transfer == MFVideoTransFunc_HLG ||
                    primaries == MFVideoPrimaries_BT2020 || nativeSub == MFVideoFormat_P010)
                    preferP010 = true;
            }
        }
        const GUID firstSub =
            enableHardware ? (preferP010 ? MFVideoFormat_P010 : MFVideoFormat_NV12)
                           : MFVideoFormat_RGB32;
        const GUID fallbackSub = preferP010 ? MFVideoFormat_NV12 : MFVideoFormat_P010;
        type->SetGUID(MF_MT_SUBTYPE, firstSub);
        hr = candidate->SetCurrentMediaType(videoStream, nullptr, type.get());
        if (FAILED(hr) && enableHardware) {
            type->SetGUID(MF_MT_SUBTYPE, fallbackSub);
            hr = candidate->SetCurrentMediaType(videoStream, nullptr, type.get());
        }
        if (FAILED(hr))
            return hr;
        s.reader = std::move(candidate);
        s.hardwareDecode = enableHardware;
        return S_OK;
    };

    auto openAndPrime = [&](bool enableHardware) -> HRESULT {
        HRESULT hr = initReader(enableHardware);
        if (FAILED(hr))
            return hr;
        try {
            s.updateType();
            s.exhausted = false;
            s.nextRaw = s.readRaw();
            if (enableHardware && s.nextRaw) {
                com_ptr<IMFMediaBuffer> buf;
                if (FAILED(s.nextRaw->sample->GetBufferByIndex(0, buf.put())) || !buf ||
                    !buf.try_as<IMFDXGIBuffer>())
                    return E_FAIL; // Decoder fell back to CPU YUV; switch to RGB32 software path.
                // Probe GPU conversion at tiny 64x64 size so opening 8K/16K clips never
                // allocates or reads back a 132 MB staging surface during construction.
                const QSize prevMax = s.maxOutputSize;
                s.maxOutputSize = QSize(64, 64);
                auto probeFrame = s.materialize(*s.nextRaw);
                s.maxOutputSize = prevMax;
                if (probeFrame.image.isNull())
                    return E_FAIL;
            }
            return S_OK;
        } catch (const winrt::hresult_error &e) {
            return e.code();
        } catch (...) {
            return E_FAIL;
        }
    };

    HRESULT hr = openAndPrime(true);
    if (FAILED(hr))
        hr = openAndPrime(false);
    check_hresult(hr);

    PROPVARIANT length{};
    check_hresult(s.reader->GetPresentationAttribute(mediaSource, MF_PD_DURATION, &length));
    if (length.vt != VT_UI8 ||
        length.uhVal.QuadPart > quint64(std::numeric_limits<qint64>::max())) {
        PropVariantClear(&length);
        throw std::runtime_error("无效的视频时长");
    }
    s.duration = static_cast<qint64>(length.uhVal.QuadPart);
    PropVariantClear(&length);
    if (s.duration <= 0)
        throw std::runtime_error("视频没有可用时长");
    if (isoEndSeconds)
        s.duration = std::max(s.duration, std::llround(*isoEndSeconds * 1e7));
}
VideoReader::~VideoReader() = default;
double VideoReader::duration() const {
    return m_state->duration / 10000000.0;
}
QSize VideoReader::size() const {
    return m_state->aperture.size();
}
bool VideoReader::usesHardwareDecode() const {
    return m_state->hardwareDecode;
}
void VideoReader::setMaxOutputSize(QSize maxSize) {
    if (m_state->maxOutputSize == maxSize)
        return;
    m_state->maxOutputSize = maxSize;
    m_state->current.reset();
}
void VideoReader::setSharedGpuOutputEnabled(bool enabled) {
    if (m_state->sharedGpuOutputEnabled == enabled)
        return;
    m_state->sharedGpuOutputEnabled = enabled;
    m_state->current.reset();
}
void VideoReader::setInterruption(std::function<bool()> interrupted) {
    m_state->interrupted = std::move(interrupted);
}
std::optional<DecodedVideoFrame> VideoReader::frameAt(double time, double tolerance) {
    auto &s = *m_state;
    if (!std::isfinite(time) || time < 0 || duration() <= 0 || time >= duration())
        return std::nullopt;
    s.checkInterruption();
    const qint64 target =
        std::clamp<qint64>(static_cast<qint64>(time * 10000000), 0, std::max<qint64>(s.duration - 1, 0));
    const qint64 slack =
        std::isfinite(tolerance) && tolerance > 0 ? std::llround(tolerance * 1e7) : 0;
    // Reuse the active VFR/long frame when `target` falls within [curPts, nextPts),
    // even if stepping backward from a later timestamp inside the same held frame.
    const auto activePts = s.currentRaw ? std::optional(s.currentRaw->presentationTime100ns)
                                        : (s.current ? std::optional(s.current->presentationTime100ns)
                                                     : std::nullopt);
    if (activePts && target >= *activePts - 5000) {
        if (s.nextRaw && s.nextRaw->presentationTime100ns > target + 5000) {
            s.lastRequest = time;
            return s.ensureCurrent();
        }
        if (!s.nextRaw && s.exhausted) {
            s.lastRequest = time;
            return s.ensureCurrent();
        }
    }
    // Backward requests reseek; far-forward ones (thumbnails, filmstrips, large cuts)
    // seek instead of decoding every intermediate frame.
    const bool needSeek =
        time < s.lastRequest - 1e-4 ||
        (s.nextRaw && target - s.nextRaw->presentationTime100ns > 20000000) ||
        (!s.current && !s.currentRaw && !s.nextRaw && s.exhausted);
    if (needSeek) {
        s.seek(target);
        // Seeking past the last keyframe on Windows MF can land at EOF, or seeking
        // into a long VFR frame can land on the NEXT keyframe after `target`.
        // Step back progressively so backward steps always yield the prior frame.
        if (!s.nextRaw || (s.nextRaw->presentationTime100ns > target + 5000 && target > 0)) {
            for (const qint64 back : {qint64(5000000), qint64(20000000), qint64(60000000), target}) {
                const qint64 fallbackPos = std::max<qint64>(target - back, 0);
                s.seek(fallbackPos);
                if (s.nextRaw && s.nextRaw->presentationTime100ns <= target + 5000)
                    break;
                if (fallbackPos == 0)
                    break;
            }
        }
    }
    s.lastRequest = time;
    // A seek lands on a key frame; within tolerance it is the answer.
    if (slack && !s.current && !s.currentRaw && s.nextRaw &&
        std::abs(s.nextRaw->presentationTime100ns - target) <= slack)
        return s.materialize(*s.nextRaw);
    while (s.nextRaw && s.nextRaw->presentationTime100ns <= target + 5000) {
        const auto curPts = s.currentRaw ? std::optional(s.currentRaw->presentationTime100ns)
                                         : (s.current ? std::optional(s.current->presentationTime100ns)
                                                      : std::nullopt);
        if (slack && curPts && *curPts >= target - slack)
            break;
        s.current.reset();
        s.currentRaw = std::move(s.nextRaw);
        s.nextRaw = s.readRaw();
    }
    // Same initial-frame fallback used by the author's wallpaper reader.
    if (auto landed = s.ensureCurrent())
        return landed;
    if (s.nextRaw)
        return s.materialize(*s.nextRaw);
    return std::nullopt;
}
std::optional<DecodedVideoFrame> VideoReader::seekKeyframeAt(double time) {
    auto &s = *m_state;
    if (!std::isfinite(time) || time < 0 || duration() <= 0)
        return std::nullopt;
    const double clamped = std::clamp(time, 0.0, std::max(duration() - 1e-4, 0.0));
    s.checkInterruption();
    const qint64 target = std::clamp<qint64>(static_cast<qint64>(clamped * 10000000), 0,
                                             std::max<qint64>(s.duration - 1, 0));
    s.seek(target);
    if (!s.nextRaw) {
        for (const qint64 back : {qint64(5000000), qint64(20000000), qint64(60000000), target}) {
            const qint64 fallbackPos = std::max<qint64>(target - back, 0);
            s.seek(fallbackPos);
            if (s.nextRaw || fallbackPos == 0)
                break;
        }
    }
    if (!s.nextRaw)
        return std::nullopt;
    s.current.reset();
    s.currentRaw = std::move(s.nextRaw);
    // Materialize the landed keyframe BEFORE prefetching the next sample so its
    // DXVA surface is converted with its exact media type and returned to the pool first.
    auto frame = s.ensureCurrent();
    s.nextRaw = s.readRaw();
    if (frame)
        s.lastRequest = frame->presentationTime100ns / 10000000.0;
    return frame;
}
std::optional<DecodedVideoFrame> VideoReader::nextFrame() {
    auto &s = *m_state;
    s.checkInterruption();
    if (!s.nextRaw)
        return std::nullopt;
    s.current.reset();
    s.currentRaw = std::move(s.nextRaw);
    s.nextRaw = s.readRaw();
    auto frame = s.ensureCurrent();
    if (frame)
        s.lastRequest = frame->presentationTime100ns / 10000000.0;
    return frame;
}
std::optional<qint64> VideoReader::peekNextPresentationTime100ns() const {
    return m_state->nextRaw ? std::optional(m_state->nextRaw->presentationTime100ns) : std::nullopt;
}
bool VideoReader::skipNextFrame() {
    auto &s = *m_state;
    s.checkInterruption();
    if (!s.nextRaw)
        return false;
    s.current.reset();
    s.currentRaw = std::move(s.nextRaw);
    s.lastRequest = s.currentRaw->presentationTime100ns / 10000000.0;
    s.nextRaw = s.readRaw();
    return true;
}
std::optional<DecodedVideoFrame> VideoReader::loopingFrameAt(double time) {
    const double safe = std::max(std::isfinite(time) ? time : 0, 0.0);
    return frameAt(std::fmod(safe, duration()));
}
} // namespace dogsc
