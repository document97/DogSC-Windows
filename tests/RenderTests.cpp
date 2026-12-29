#include "render/D3D11ImagePipeline.h"
#include "render/SharedFrameBackground.h"
#include "render/SharedFrameRenderer.h"
#include <QElapsedTimer>
#include <QtTest>
#include <dxgi.h>
#include <vector>
#include <wrl/client.h>
using namespace dogsc;
class RenderTests : public QObject {
    Q_OBJECT
  private slots:
    void transparentPixelsArePremultipliedBeforeFilteredSampling() {
        D3D11ImagePipeline gpu;
        QImage raster(2, 2, QImage::Format_RGBA8888);
        raster.fill(Qt::transparent);
        raster.setPixelColor(0, 0, QColor(Qt::white));
        raster.setPixelColor(0, 1, QColor(Qt::white));
        GpuLayer layer;
        layer.image = gpu.upload(raster);
        QVERIFY(layer.image.premultiplied);
        layer.destination = {0, 0, 64, 64};
        const auto image = gpu.readback(gpu.composite({64, 64}, {layer}));
        const auto edge = image.pixelColor(32, 32);
        QVERIFY(edge.alpha() > 100 && edge.alpha() < 150);
        QVERIFY(edge.red() > 250 && edge.green() > 250 && edge.blue() > 250);
    }
    void backgroundDotsHaveNoFalseTileSeamsAndOpacityDoesNotFadeTheBase() {
        D3D11ImagePipeline gpu;
        SharedFrameBackground background(gpu);
        const auto dots = gpu.readback(
            background.pattern(BackgroundPatternPreset::architecturalDots, {256, 256}, 1, 1));
        // The short-edge minimum makes a 9 px logical tile. All pixels along
        // its edge remain the plain opaque authored background.
        const auto base = dots.pixelColor(0, 0);
        QCOMPARE(base.alpha(), 255);
        for (int x = 0; x < dots.width(); ++x)
            QCOMPARE(dots.pixelColor(x, 0), base);
        QVERIFY(dots.pixelColor(4, 4).red() < base.red());
        const auto invisible = gpu.readback(
            background.pattern(BackgroundPatternPreset::architecturalDots, {256, 256}, 1, 0));
        QCOMPARE(invisible.pixelColor(4, 4), base);
        const auto faint = gpu.readback(
            background.pattern(BackgroundPatternPreset::architecturalDots, {256, 256}, 1, .25));
        QVERIFY(faint.pixelColor(4, 4).red() > dots.pixelColor(4, 4).red());
        QCOMPARE(faint.pixelColor(4, 4).alpha(), 255);
    }
    void backgroundTileCacheIsQuantizedAndBoundedAndAnimationMovesOnlyThePhase() {
        D3D11ImagePipeline gpu;
        SharedFrameBackground background(gpu);
        background.pattern(BackgroundPatternPreset::obsidianGrid, {96, 96}, 1, .50);
        const auto bytes = background.cachedTileBytes();
        background.pattern(BackgroundPatternPreset::obsidianGrid, {96, 96}, 1, .501);
        QCOMPARE(background.cachedTileCount(), 1);
        QCOMPARE(background.cachedTileBytes(), bytes);
        for (int i = 1; i <= 70; ++i)
            background.pattern(BackgroundPatternPreset::midnightDots, {96, 96}, 1, i / 100.0);
        QVERIFY(background.cachedTileCount() <= 48);
        QVERIFY(background.cachedTileBytes() <= 64 * 1024 * 1024);
        FrameBackgroundScene scene;
        scene.source = {BackgroundSource::Kind::dynamicFlow, "星辉漫步点阵"};
        const auto at0 = gpu.readback(background.render(scene, {128, 128}, {}, 0));
        const auto cached = background.cachedTileCount();
        const auto at2 = gpu.readback(background.render(scene, {128, 128}, {}, 2));
        QVERIFY(at0 != at2);
        QCOMPARE(background.cachedTileCount(), cached);
        scene.source.value = "赛博微流网格";
        const auto moving = gpu.readback(background.render(scene, {128, 128}, {}, 2));
        const auto plan =
            backgroundPatternTilePlan(BackgroundPatternPreset::obsidianGrid, {128, 128}, 1, 1);
        const auto expected = gpu.readback(
            background.pattern(BackgroundPatternPreset::obsidianGrid, {128, 128}, 1, 1,
                               {std::fmod(2 * plan.requestedSize * .10, plan.requestedSize),
                                -std::fmod(2 * plan.requestedSize * .065, plan.requestedSize)}));
        QCOMPARE(moving, expected);
        background.resetCache();
        QCOMPARE(background.cachedTileCount(), 0);
        QCOMPARE(background.cachedTileBytes(), 0);
    }
    void wallpaperUsesCenteredAspectFillAndBlurKeepsTheCanvasCovered() {
        D3D11ImagePipeline gpu;
        SharedFrameBackground background(gpu);
        QImage raster(128, 32, QImage::Format_RGBA8888);
        raster.fill(Qt::green);
        for (int y = 0; y < raster.height(); ++y)
            for (int x = 48; x < 80; ++x)
                raster.setPixelColor(x, y, x < 64 ? Qt::red : Qt::blue);
        const auto source = gpu.upload(raster);
        const auto filled = gpu.readback(background.wallpaper(source, {64, 64}));
        QVERIFY(filled.pixelColor(8, 8).red() > 240);
        QVERIFY(filled.pixelColor(56, 56).blue() > 240);
        QCOMPARE(filled.pixelColor(0, 0).alpha(), 255);
        const auto blurred = gpu.readback(background.wallpaper(source, {64, 64}, 3));
        QVERIFY(blurred.pixelColor(31, 31).red() > 0 && blurred.pixelColor(31, 31).blue() > 0);
        QCOMPARE(blurred.pixelColor(0, 0).alpha(), 255);
        FrameBackgroundScene missing;
        missing.source = {BackgroundSource::Kind::projectImage, "assets/missing.png"};
        QCOMPARE(gpu.readback(background.render(missing, {64, 64})).pixelColor(32, 32),
                 QColor::fromRgb(0x2d3342));
    }
    void srgbTexturesBlendInLinearSpaceAndRetainStraightAlpha() {
        D3D11ImagePipeline gpu;
        QImage source(16, 16, QImage::Format_RGBA8888);
        source.fill(Qt::white);
        GpuLayer layer;
        layer.image = gpu.upload(source);
        layer.destination = {0, 0, 16, 16};
        layer.opacity = .5;
        const auto overBlack = gpu.readback(gpu.composite({16, 16}, {layer}, Qt::black));
        const auto color = overBlack.pixelColor(8, 8);
        // A half-intensity linear white is sRGB 188, rather than 128.
        QVERIFY(std::abs(color.red() - 188) <= 1);
        QCOMPARE(color.red(), color.green());
        QCOMPARE(color.alpha(), 255);
        const auto transparent = gpu.readback(gpu.composite({16, 16}, {layer}));
        QCOMPARE(transparent.pixelColor(8, 8).red(), 255);
        QVERIFY(std::abs(transparent.pixelColor(8, 8).alpha() - 128) <= 1);
        GpuLayer solid;
        solid.destination = {0, 0, 16, 16};
        solid.color = QColor(255, 0, 0, 128);
        const auto red = gpu.readback(gpu.composite({16, 16}, {solid}));
        QCOMPARE(red.pixelColor(8, 8).red(), 255);
        QCOMPARE(red.pixelColor(8, 8).alpha(), 128);
    }
    void sourceCropMirroringAndProjectionUseNativePixels() {
        D3D11ImagePipeline gpu;
        QImage source(64, 64, QImage::Format_RGBA8888);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x)
                source.setPixelColor(x, y, x < 32 ? Qt::red : Qt::blue);
        GpuLayer layer;
        layer.image = gpu.upload(source);
        layer.destination = {10, 10, 64, 64};
        const auto quad = projectScreen(layer.destination, 18, -12, 14, 1.1);
        const auto inverse = D3D11ImagePipeline::inverseProjection(quad, layer.destination);
        QVERIFY(inverse);
        layer.canvasToLayer = *inverse;
        layer.mirrored = true;
        const auto image = gpu.readback(gpu.composite({96, 96}, {layer}, Qt::green));
        const auto left = quad.project({26, 42}, layer.destination),
                   right = quad.project({58, 42}, layer.destination);
        QVERIFY(left && right);
        QVERIFY(image.pixelColor(qRound(left->x), qRound(left->y)).blue() > 230);
        QVERIFY(image.pixelColor(qRound(right->x), qRound(right->y)).red() > 230);
        QCOMPARE(image.pixelColor(0, 0), QColor(Qt::green));
        layer.canvasToLayer = QTransform{};
        layer.mirrored = false;
        layer.normalizedSource = {.5, 0, .5, 1};
        const auto cropped = gpu.readback(gpu.composite({96, 96}, {layer}));
        QVERIFY(cropped.pixelColor(30, 30).blue() > 230);
        QCOMPARE(cropped.pixelColor(0, 0).alpha(), 0);
    }
    void coverageIsLinearAndBlurStaysOnGpu() {
        D3D11ImagePipeline gpu;
        QImage coverage(16, 16, QImage::Format_Grayscale8);
        coverage.fill(128);
        GpuLayer layer;
        layer.destination = {0, 0, 16, 16};
        layer.color = Qt::white;
        layer.coverage = gpu.uploadCoverage(coverage);
        layer.coverageRect = layer.destination;
        const auto masked = gpu.readback(gpu.composite({16, 16}, {layer}));
        QCOMPARE(masked.pixelColor(8, 8).alpha(), 128);
        QCOMPARE(masked.pixelColor(8, 8).red(), 255);
        GpuLayer point;
        point.destination = {30, 30, 4, 4};
        point.color = Qt::white;
        const auto raster = gpu.composite({64, 64}, {point});
        const auto blurred = gpu.gaussianBlur(raster, 3);
        QVERIFY(blurred.texture.Get() != raster.texture.Get());
        const auto image = gpu.readback(blurred);
        QVERIFY(image.pixelColor(32, 32).alpha() > 0 && image.pixelColor(32, 32).alpha() < 255);
        QVERIFY(image.pixelColor(26, 32).alpha() > 0);
        QCOMPARE(image.pixelColor(0, 0).alpha(), 0);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 gpu.gaussianBlur(raster, std::numeric_limits<double>::infinity()));
    }
    void gpuCameraBeautyShaderIdentityMaskAndDarkProtectionContracts() {
        D3D11ImagePipeline gpu;
        gpu.beginFrame();
        QImage frame(96, 96, QImage::Format_RGBA8888);
        const QColor beigeWall(190, 148, 120);
        const QColor darkEye(10, 8, 7);
        frame.fill(beigeWall);
        for (int y = 34; y < 39; ++y)
            for (int x = 44; x < 52; ++x)
                frame.setPixelColor(x, y, darkEye);

        const auto src = gpu.uploadFrame(frame);
        // (0, 0) must be a strict zero-pass identity.
        const auto untouched = gpu.applyCameraBeauty(src, {0.0, 0.0});
        QCOMPARE(untouched.texture.Get(), src.texture.Get());

        CameraBeautyFaceRegion face;
        face.centerX = 0.5f;
        face.centerY = 0.42f;
        face.radiusX = 0.18f;
        face.radiusY = 0.22f;
        face.opacity = 1.0f;

        const auto beautified = gpu.applyCameraBeauty(src, {0.60, 0.70}, {face});
        QVERIFY(beautified.isValid());
        QVERIFY(beautified.texture.Get() != src.texture.Get());
        const QImage out = gpu.readback(beautified);

        // Background skin-colored wall outside face+neck region is 100% unchanged.
        QCOMPARE(out.pixelColor(4, 4), beigeWall);
        QCOMPARE(out.pixelColor(90, 10), beigeWall);
        // Dark eye/brow pixels inside the face stay protected.
        const QColor eyeOut = out.pixelColor(48, 36);
        QVERIFY(std::abs(eyeOut.red() - darkEye.red()) <= 1);
        QVERIFY(std::abs(eyeOut.green() - darkEye.green()) <= 1);
        QVERIFY(std::abs(eyeOut.blue() - darkEye.blue()) <= 1);
        // Face cheek and neck bridge skin are lifted cleanly.
        const QColor faceOut = out.pixelColor(48, 48);
        const QColor neckOut = out.pixelColor(48, 64);
        QVERIFY(faceOut.red() > beigeWall.red());
        QVERIFY(faceOut.blue() > beigeWall.blue());
        QVERIFY(neckOut.red() > beigeWall.red());
    }

    void phase6ScreenOpticsColorGradingAndMotionBlurGpuContracts() {
        D3D11ImagePipeline gpu;
        gpu.beginFrame();

        QImage frame(96, 96, QImage::Format_RGBA8888);
        for (int y = 0; y < 96; ++y) {
            for (int x = 0; x < 96; ++x) {
                const bool stripe = ((x / 8) % 2) == 0;
                frame.setPixelColor(x, y, stripe ? QColor(220, 90, 40) : QColor(40, 140, 210));
            }
        }
        const auto src = gpu.uploadFrame(frame);

        // 1. Neutral optics + color is a strict zero-cost identity skip.
        const auto identity = gpu.applyScreenOptics(src, ScreenLook{}, PictureColor{});
        QCOMPARE(identity.texture.Get(), src.texture.Get());

        // 2. Monochrome color grading collapses chroma cleanly (R == G == B).
        PictureColor mono;
        mono.look = PictureColor::Look::monochrome;
        const auto monoGpu = gpu.applyScreenOptics(src, ScreenLook{}, mono);
        QVERIFY(monoGpu.isValid());
        QVERIFY(monoGpu.texture.Get() != src.texture.Get());
        const QImage monoOut = gpu.readback(monoGpu);
        const QColor monoPx = monoOut.pixelColor(48, 48);
        QVERIFY(std::abs(monoPx.red() - monoPx.green()) <= 2);
        QVERIFY(std::abs(monoPx.green() - monoPx.blue()) <= 2);

        // 3. Vignette darkens corners relative to center.
        ScreenLook vigLook;
        vigLook.vignette = 0.85;
        const auto vigGpu = gpu.applyScreenOptics(src, vigLook, PictureColor{});
        QVERIFY(vigGpu.isValid());
        const QImage vigOut = gpu.readback(vigGpu);
        const int centerLuma = vigOut.pixelColor(48, 48).red() + vigOut.pixelColor(48, 48).green() +
                               vigOut.pixelColor(48, 48).blue();
        const int cornerLuma = vigOut.pixelColor(1, 1).red() + vigOut.pixelColor(1, 1).green() +
                               vigOut.pixelColor(1, 1).blue();
        QVERIFY(cornerLuma < centerLuma);

        // 4. All 6 LensTextures compile and execute cleanly on GPU.
        const LensTexture allTextures[] = {LensTexture::crt,     LensTexture::vhs,
                                           LensTexture::fisheye, LensTexture::film,
                                           LensTexture::macro,   LensTexture::prism};
        for (LensTexture tex : allTextures) {
            ScreenLook texLook;
            texLook.texture = tex;
            texLook.textureStrength = 0.7;
            texLook.scanlineStrength = 0.5;
            const auto texGpu = gpu.applyScreenOptics(src, texLook, PictureColor{}, {0.5, 0.5}, 1.0, 0.5);
            QVERIFY(texGpu.isValid());
            QVERIFY(texGpu.texture.Get() != src.texture.Get());
        }

        // 5. ScreenExposure: inactive is zero-cost skip; active blurs along horizontal flow.
        const auto shutterSkip = gpu.applyScreenExposure(src, ScreenExposure{});
        QCOMPARE(shutterSkip.texture.Get(), src.texture.Get());

        ScreenExposure flow;
        flow.constant = {12.0, 0.0};
        flow.strength = 0.85;
        const auto shutterGpu = gpu.applyScreenExposure(src, flow);
        QVERIFY(shutterGpu.isValid());
        QVERIFY(shutterGpu.texture.Get() != src.texture.Get());
        const QImage shutterOut = gpu.readback(shutterGpu);
        // Stripe boundary pixel should blend orange & blue instead of staying pure orange.
        const QColor edgePx = shutterOut.pixelColor(8, 48);
        QVERIFY(edgePx.red() > 60 && edgePx.blue() > 60);
    }

    void phase16ZeroCopyGpuHandoffDynamicUploadAndDownsampledBlurPerfContract() {
        D3D11ImagePipeline gpu;
        QVERIFY(gpu.adapterLuid() != 0);

        // 1. DYNAMIC uploadFrame pixel parity + 60x 1080p timing.
        QImage solid1080(1920, 1080, QImage::Format_RGBA8888);
        solid1080.fill(QColor(42, 168, 224, 255));
        gpu.beginFrame();
        const auto uploaded = gpu.uploadFrame(solid1080);
        QVERIFY(uploaded.isValid());
        const QColor upPx = gpu.readback(uploaded).pixelColor(960, 540);
        QVERIFY(std::abs(upPx.red() - 42) <= 2);
        QVERIFY(std::abs(upPx.green() - 168) <= 2);
        QVERIFY(std::abs(upPx.blue() - 224) <= 2);
        QCOMPARE(upPx.alpha(), 255);

        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < 60; ++i) {
            gpu.beginFrame();
            QVERIFY(gpu.uploadFrame(solid1080).isValid());
        }
        const double uploadAvgMs = double(timer.nsecsElapsed()) / (60.0 * 1e6);
        qInfo() << "[Phase16 Perf] DYNAMIC uploadFrame 1080p avg ms:" << uploadAvgMs;

        // 2. Cross-device DXGI shared texture zero-copy import parity + LUID guard + 60x 1080p timing.
        D3D11ImagePipeline producer;
        QCOMPARE(producer.adapterLuid(), gpu.adapterLuid());
        std::vector<uint32_t> bgra(1920u * 1080u, 0xFF2AA8E0u); // B=224, G=168, R=42, A=255
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = 1920;
        desc.Height = 1080;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
        D3D11_SUBRESOURCE_DATA initData{};
        initData.pSysMem = bgra.data();
        initData.SysMemPitch = 1920 * 4;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> sharedTex;
        QCOMPARE(producer.device()->CreateTexture2D(&desc, &initData, &sharedTex), S_OK);
        producer.context()->Flush();
        Microsoft::WRL::ComPtr<IDXGIResource> dxgiRes;
        QCOMPARE(sharedTex.As(&dxgiRes), S_OK);
        HANDLE sharedHandle = nullptr;
        QCOMPARE(dxgiRes->GetSharedHandle(&sharedHandle), S_OK);
        QVERIFY(sharedHandle != nullptr);

        SharedGpuFrame frame;
        frame.sharedHandle = sharedHandle;
        frame.adapterLuid = producer.adapterLuid();
        frame.surfaceId = 4242;
        frame.frameSerial = 1;
        frame.size = QSize(1920, 1080);
        frame.owner = std::shared_ptr<void>(sharedTex.Get(), [tex = sharedTex](void *) {});

        gpu.beginFrame();
        const auto imported = gpu.importSharedFrame(frame);
        QVERIFY(imported.isValid());
        const QColor impPx = gpu.readback(imported).pixelColor(960, 540);
        QVERIFY(std::abs(impPx.red() - 42) <= 2);
        QVERIFY(std::abs(impPx.green() - 168) <= 2);
        QVERIFY(std::abs(impPx.blue() - 224) <= 2);
        QCOMPARE(impPx.alpha(), 255);

        SharedGpuFrame wrongAdapter = frame;
        wrongAdapter.adapterLuid ^= 1ULL;
        QVERIFY(!gpu.importSharedFrame(wrongAdapter).isValid());

        timer.restart();
        for (int i = 0; i < 60; ++i) {
            gpu.beginFrame();
            frame.frameSerial = quint64(i + 2);
            QVERIFY(gpu.importSharedFrame(frame).isValid());
        }
        const double importAvgMs = double(timer.nsecsElapsed()) / (60.0 * 1e6);
        qInfo() << "[Phase16 Perf] importSharedFrame 1080p avg ms:" << importAvgMs;

        // 3. Downsampled SharedFrameBackground::wallpaper blur parity + timing.
        SharedFrameBackground background(gpu);
        gpu.beginFrame();
        const auto wallSrc = gpu.uploadFrame(solid1080);
        const auto blurred = background.wallpaper(wallSrc, QSize(1920, 1080), 28.0);
        QVERIFY(blurred.isValid());
        QCOMPARE(blurred.extent.width, 1920.0);
        QCOMPARE(blurred.extent.height, 1080.0);
        QVERIFY(blurred.size.width() < 1920 && blurred.size.height() < 1080);
        const QImage blurImg = gpu.readback(blurred);
        const QColor blurPx = blurImg.pixelColor(blurImg.width() / 2, blurImg.height() / 2);
        QVERIFY(std::abs(blurPx.red() - 42) <= 4);
        QVERIFY(std::abs(blurPx.green() - 168) <= 4);
        QVERIFY(std::abs(blurPx.blue() - 224) <= 4);
        QCOMPARE(blurPx.alpha(), 255);

        timer.restart();
        for (int i = 0; i < 30; ++i) {
            gpu.beginFrame();
            const auto srcLoop = gpu.uploadFrame(solid1080);
            QVERIFY(background.wallpaper(srcLoop, QSize(1920, 1080), 28.0).isValid());
        }
        const double blurAvgMs = double(timer.nsecsElapsed()) / (30.0 * 1e6);
        qInfo() << "[Phase16 Perf] downsampled wallpaper blur(28) 1080p avg ms:" << blurAvgMs;

        // 4. GPU UV cameraContentCrop eliminates black letterbox bars without CPU QImage::copy.
        QImage camImg(200, 100, QImage::Format_RGBA8888);
        camImg.fill(Qt::black);
        for (int y = 0; y < 100; ++y) {
            for (int x = 50; x < 150; ++x) {
                camImg.setPixelColor(x, y, QColor(30, 230, 40));
            }
        }
        SharedFrameRenderer renderer(gpu);
        FrameScene scene;
        scene.canvasSize = QSizeF(200, 200);
        scene.layerOrder = {FrameLayerRole::background, FrameLayerRole::camera};
        FrameCameraScene cam;
        cam.rect = {50, 50, 100, 100};
        cam.opacity = 1.0;
        scene.camera = cam;
        gpu.beginFrame();
        SharedFrameRenderResources res;
        res.screen = gpu.transparentFrame({200, 200});
        res.camera = gpu.uploadFrame(camImg);
        res.cameraContentCrop = NormalizedCrop{0.25, 0.0, 0.5, 1.0};
        const QImage camOut = gpu.readback(renderer.render(scene, res));
        for (const int x : {55, 100, 145}) {
            const QColor px = camOut.pixelColor(x, 100);
            QVERIFY2(px.green() > 200 && px.red() < 60 && px.blue() < 70, qPrintable(px.name()));
        }
    }
};
QTEST_GUILESS_MAIN(RenderTests)
#include "RenderTests.moc"
