// Pixel contracts for the Direct3D 11 lowering of SharedFrameRenderer.swift.
#include "core/TitleArtworkRenderer.h"
#include "render/SharedFrameRenderer.h"
#include "render/WebView2HtmlRenderer.h"
#include <QtTest>
#include <numbers>
using namespace dogsc;
namespace {
constexpr QSize canvasSize(640, 360);
QImage quadrants(QSize size) {
    QImage image(size, QImage::Format_RGBA8888);
    for (int y = 0; y < size.height(); ++y)
        for (int x = 0; x < size.width(); ++x) {
            const bool right = x >= size.width() / 2, bottom = y >= size.height() / 2;
            image.setPixelColor(x, y,
                                bottom ? (right ? QColor(Qt::yellow) : QColor(Qt::blue))
                                       : (right ? QColor(Qt::green) : QColor(Qt::red)));
        }
    return image;
}
QImage solid(QSize size, QColor color) {
    QImage image(size, QImage::Format_RGBA8888);
    image.fill(color);
    return image;
}
FrameScene sceneFor(const RecorderProject &project, QSizeF canvas = canvasSize) {
    FrameSceneRequest request;
    request.canvasSize = canvas;
    request.sourceAspectRatio = 16.0 / 9;
    return evaluateFrameScene(project, request);
}
QColor at(const QImage &image, double x, double y) {
    return image.pixelColor(qRound(x - .5), qRound(y - .5));
}
bool similar(QColor a, QColor b, int tolerance = 6) {
    return std::abs(a.red() - b.red()) <= tolerance &&
           std::abs(a.green() - b.green()) <= tolerance &&
           std::abs(a.blue() - b.blue()) <= tolerance && std::abs(a.alpha() - b.alpha()) <= tolerance;
}
int luminance(QColor c) {
    return (c.red() * 2 + c.green() * 5 + c.blue()) / 8;
}
struct Fixture {
    D3D11ImagePipeline gpu;
    SharedFrameRenderer renderer{gpu};
    GpuImage gray;
    Fixture() {
        gray = gpu.composite(canvasSize, {}, QColor(128, 128, 128));
    }
    QImage render(const FrameScene &scene, SharedFrameRenderResources resources,
                  bool overGray = true) {
        gpu.beginFrame();
        if (overGray)
            resources.preparedBackground = gray;
        return gpu.readback(renderer.render(scene, resources));
    }
    SharedFrameRenderResources screen(const QImage &image) {
        SharedFrameRenderResources resources;
        resources.screen = gpu.upload(image);
        return resources;
    }
};
} // namespace
class FrameRenderTests : public QObject {
    Q_OBJECT
  private slots:
    void continuousCornerMasksUseTheNinePartAtlas() {
        const auto wide = ContinuousCornerMask::rasterize({200, 100}, 20);
        QCOMPARE(wide.cap, 42);
        QCOMPARE(wide.coverage.size(), QSize(86, 86));
        QCOMPARE(wide.width, 200);
        QCOMPARE(wide.coverage.pixelColor(0, 0).alpha(), 0);
        QCOMPARE(wide.coverage.pixelColor(43, 43).alpha(), 255);
        QCOMPARE(wide.coverage.pixelColor(43, 0).alpha(), 255);
        // The continuous transition starts 1.53 radii from the corner, so a
        // pixel one radius along the top edge is not yet fully covered.
        QVERIFY(wide.coverage.pixelColor(20, 0).alpha() < 255);
        const auto compact = ContinuousCornerMask::rasterize({40, 30}, 6);
        QCOMPARE(compact.cap, 0);
        QCOMPARE(compact.coverage.size(), QSize(40, 30));
        for (int x = 0; x < 40; ++x)
            QVERIFY(std::abs(compact.coverage.pixelColor(x, 3).alpha() -
                             compact.coverage.pixelColor(39 - x, 26).alpha()) <= 1);
        const auto circle = ContinuousCornerMask::shapePath({50, 50}, 40);
        QVERIFY(circle.contains(QPointF(25, 1)) && !circle.contains(QPointF(2, 2)));
        QVERIFY(ContinuousCornerMask::cacheKey({100.5, 50}, 8) !=
                ContinuousCornerMask::cacheKey({100, 50}, 8));
        QCOMPARE(ContinuousCornerMask::cacheKey({100, 50}, 80),
                 ContinuousCornerMask::cacheKey({100, 50}, 25));
    }
    void screenCardIsRoundedShadowedAndSampledFromItsCrop() {
        Fixture f;
        RecorderProject project;
        auto scene = sceneFor(project);
        QVERIFY(scene.screen.shadow);
        const auto image = f.render(scene, f.screen(quadrants({1280, 720})));
        const auto r = scene.screen.finalRect;
        QVERIFY(similar(at(image, r.x + r.width * .25, r.y + r.height * .25), Qt::red));
        QVERIFY(similar(at(image, r.x + r.width * .75, r.y + r.height * .25), Qt::green));
        QVERIFY(similar(at(image, r.x + r.width * .25, r.y + r.height * .75), Qt::blue));
        QVERIFY(similar(at(image, r.x + r.width * .75, r.y + r.height * .75), Qt::yellow));
        // Rounded: the corner pixel is not the source colour.
        QVERIFY(!similar(at(image, r.x + .5, r.y + .5), Qt::red, 40));
        // The offset shadow darkens the background just below the card.
        QVERIFY(luminance(at(image, r.midX(), r.maxY() + 3)) < 120);
        QVERIFY(similar(at(image, 3, 3), QColor(128, 128, 128), 1));
        // The authored crop is sampled straight into the final rectangle.
        project.canvas.crop = {.5, .5, .5, .5};
        const auto cropped = f.render(sceneFor(project), f.screen(quadrants({1280, 720})));
        QVERIFY(similar(at(cropped, r.midX(), r.midY()), Qt::yellow));
        QVERIFY(similar(at(cropped, r.x + r.width * .1, r.y + r.height * .1), Qt::yellow));
    }
    void zoomMapsTheSourceOnceIntoTheFinalRectangle() {
        Fixture f;
        RecorderProject project;
        project.canvas.shadowStrength = 0;
        auto scene = sceneFor(project);
        auto &s = scene.screen;
        const auto base = s.finalRect;
        s.finalRect = {base.midX() - base.width, base.midY() - base.height, base.width * 2,
                       base.height * 2};
        s.projectedQuad = {{s.finalRect.x, s.finalRect.y},
                           {s.finalRect.maxX(), s.finalRect.y},
                           {s.finalRect.maxX(), s.finalRect.maxY()},
                           {s.finalRect.x, s.finalRect.maxY()}};
        const auto image = f.render(scene, f.screen(quadrants({1280, 720})));
        // The quadrant boundary stays at the zoom centre.
        QVERIFY(similar(at(image, base.midX() - 3, base.midY() - 3), Qt::red));
        QVERIFY(similar(at(image, base.midX() + 3, base.midY() + 3), Qt::yellow));
        QVERIFY(similar(at(image, 2, 2), Qt::red));
    }
    void perspectiveScreenIsProjectedWithItsBorder() {
        Fixture f;
        RecorderProject project;
        project.canvas.shadowStrength = 0;
        auto scene = sceneFor(project);
        auto &s = scene.screen;
        s.borderWidth = 4;
        s.borderColor = HexColor{0xffffff};
        s.borderOpacity = 1;
        const auto plane = s.projectionRect();
        s.projectedQuad = projectScreen(plane, 0, 28, 0, 1.2);
        QVERIFY(!SharedFrameRenderer::isIdentityProjection(s));
        const auto image = f.render(scene, f.screen(quadrants({1280, 720})));
        const auto red = s.projectedQuad.project(
                       {plane.x + plane.width * .25, plane.y + plane.height * .25}, plane),
                   yellow = s.projectedQuad.project(
                       {plane.x + plane.width * .75, plane.y + plane.height * .75}, plane);
        QVERIFY(red && yellow);
        QVERIFY(similar(at(image, red->x, red->y), Qt::red, 10));
        QVERIFY(similar(at(image, yellow->x, yellow->y), Qt::yellow, 10));
        // The border travels with the quad: just outside the projected left
        // edge midpoint is white, not the plane rectangle's edge.
        const auto edge = s.projectedQuad.project({plane.x - 2, plane.midY()}, plane);
        QVERIFY(edge);
        QVERIFY(similar(at(image, edge->x, edge->y), Qt::white, 30));
        const auto bounds = s.projectedQuad.bounds();
        QVERIFY(similar(at(image, bounds.x - 8, bounds.midY()), QColor(128, 128, 128), 1));
    }
    void windowChromeDrawsToolbarControlsAndTitle() {
        Fixture f;
        RecorderProject project;
        project.canvas.shadowStrength = 0;
        project.canvas.screenFrame = ScreenFrameStyle::windowLight;
        project.canvas.screenFrameTitle = "DogSC 演示";
        auto scene = sceneFor(project);
        QVERIFY(scene.screen.decoration);
        const auto chrome = *scene.screen.decoration;
        const auto image = f.render(scene, f.screen(quadrants({1280, 720})));
        const auto toolbar = chrome.toolbarRect;
        const auto toolbarColor = QColor::fromRgb(QRgb(chrome.toolbarColor.rgb24));
        QVERIFY(similar(at(image, toolbar.maxX() - toolbar.height, toolbar.midY()), toolbarColor, 3));
        const double diameter = std::min(std::max(toolbar.height * .23, 1.5), toolbar.height * .32);
        const double margin = std::max(toolbar.height * .31, diameter);
        QVERIFY(similar(at(image, toolbar.x + margin + diameter / 2, toolbar.midY()),
                     QColor::fromRgb(0xFF5F57), 25));
        int titlePixels = 0;
        for (int x = int(toolbar.midX() - toolbar.width * .2); x < toolbar.midX() + toolbar.width * .2;
             ++x)
            for (int y = int(toolbar.y); y < toolbar.maxY(); ++y)
                titlePixels += !similar(image.pixelColor(x, y), toolbarColor, 12);
        QVERIFY(titlePixels > 10);
        QCOMPARE(f.renderer.cachedTextCount(), 1);
        const auto content = scene.screen.finalRect;
        QVERIFY(similar(at(image, content.x + content.width * .25, content.y + content.height * .25),
                     Qt::red));
        // A tilted chrome card is lowered at native density and projected once.
        auto tilted = scene;
        const auto plane = tilted.screen.projectionRect();
        tilted.screen.projectedQuad = projectScreen(plane, 12, -18, 0, 1.1);
        const auto projected = f.render(tilted, f.screen(quadrants({1280, 720})));
        const auto point = tilted.screen.projectedQuad.project(
            {content.x + content.width * .75, content.y + content.height * .75}, plane);
        QVERIFY(point);
        QVERIFY(similar(at(projected, point->x, point->y), Qt::yellow, 12));
        const auto bar = tilted.screen.projectedQuad.project(
            {toolbar.maxX() - toolbar.height, toolbar.midY()}, plane);
        QVERIFY(similar(at(projected, bar->x, bar->y), toolbarColor, 12));
    }
    void deviceChromeKeepsThePixelsInsideTheBezel() {
        Fixture f;
        RecorderProject project;
        project.canvas.screenFrame = ScreenFrameStyle::deviceTablet;
        const auto scene = sceneFor(project);
        QVERIFY(scene.screen.decoration);
        const auto image = f.render(scene, f.screen(quadrants({1280, 720})));
        const auto outer = scene.screen.decoration->outerRect;
        const auto content = scene.screen.finalRect;
        QVERIFY(similar(at(image, content.x + content.width * .25, content.y + content.height * .25),
                     Qt::red));
        // The bezel between outer and content edges is dark graphite.
        QVERIFY(luminance(at(image, (outer.x + content.x) / 2, content.midY())) < 60);
    }
    void cursorRotatesAnticlockwiseAndClicksSurroundThePointer() {
        Fixture f;
        RecorderProject project;
        project.canvas.shadowStrength = 0;
        auto scene = sceneFor(project);
        const CursorAssetMetrics metrics({0, 0}, {22, 44}, HexColor{0xEDA647});
        const auto layout = cursorLayout({320, 180}, 360, 2, metrics);
        QVERIFY(layout);
        FrameCursorScene cursor{"system.arrow", metrics, {.5, .5}, *layout};
        cursor.isClicking = true;
        cursor.clickPhase = PointerClickPhase{.3, .1, .3, "down"};
        cursor.clickStyle = CursorClickEffectStyle::burst;
        cursor.clickOpacity = 1;
        const auto layer = SharedFrameRenderer::cursorLayer({22, 44}, cursor);
        QVERIFY(layer && !layer->clicks.isEmpty());
        for (const auto &shape : layer->clicks) {
            QVERIFY(layer->footprint.x <= shape.rect.x + 1e-9);
            QVERIFY(layer->footprint.maxX() >= shape.rect.maxX() - 1e-9);
        }
        scene.cursor = cursor;
        scene.layerOrder = {FrameLayerRole::background, FrameLayerRole::cursor};
        auto resources = f.screen(quadrants({1280, 720}));
        resources.cursor = f.gpu.upload(solid({22, 44}, Qt::blue));
        const auto sprite = layer->sprite;
        cursor.isClicking = false;
        scene.cursor = cursor;
        auto image = f.render(scene, resources);
        QVERIFY(similar(at(image, sprite.midX(), sprite.midY()), Qt::blue));
        // Positive rotation turns anticlockwise on screen about the hotspot:
        // the sprite hanging below the pointer swings to its right.
        cursor.rotationRadians = std::numbers::pi / 2;
        scene.cursor = cursor;
        image = f.render(scene, resources);
        const double dx = sprite.midX() - layout->pointer.x, dy = sprite.midY() - layout->pointer.y;
        QVERIFY(similar(at(image, layout->pointer.x + dy, layout->pointer.y - dx), Qt::blue));
        QVERIFY(similar(at(image, sprite.midX(), sprite.midY()), QColor(128, 128, 128), 2));
        // A click ring is drawn beneath the sprite around the pointer.
        cursor.rotationRadians = 0;
        cursor.isClicking = true;
        cursor.clickStyle = CursorClickEffectStyle::ripple;
        scene.cursor = cursor;
        const auto clicking = SharedFrameRenderer::cursorLayer({22, 44}, cursor);
        image = f.render(scene, resources);
        const auto ring = clicking->clicks.back().rect;
        QVERIFY(!similar(at(image, ring.x + 1.5, ring.midY()), QColor(128, 128, 128), 4));
    }
    void cameraIsMirroredBorderedShadowedAndFaded() {
        Fixture f;
        RecorderProject project;
        auto scene = sceneFor(project);
        FrameCameraScene camera;
        camera.rect = {420, 200, 160, 120};
        camera.contentFill = cameraContentFill(320, 240, camera.rect);
        camera.cornerRadius = 0;
        camera.borderWidth = 4;
        camera.isMirrored = true;
        camera.shadow = FrameShadow{HexColor{HexColor::black}, 1, 6, {0, 8}};
        scene.camera = camera;
        scene.layerOrder = {FrameLayerRole::background, FrameLayerRole::camera};
        auto resources = f.screen(quadrants({1280, 720}));
        QImage source(320, 240, QImage::Format_RGBA8888);
        for (int x = 0; x < 320; ++x)
            for (int y = 0; y < 240; ++y)
                source.setPixelColor(x, y, x < 160 ? Qt::green : Qt::magenta);
        resources.camera = f.gpu.upload(source);
        auto image = f.render(scene, resources);
        QVERIFY(similar(at(image, 440, 260), Qt::magenta));
        QVERIFY(similar(at(image, 560, 260), Qt::green));
        QVERIFY(similar(at(image, 418, 260), Qt::white));
        QVERIFY(luminance(at(image, 500, 329)) < 100);
        scene.camera->opacity = .5;
        image = f.render(scene, resources);
        const auto faded = at(image, 560, 260);
        QVERIFY(faded.green() > 140 && faded.red() > 60 && faded.red() < 200);
    }
    void focusAndSpotlightDimOnlyOutsideTheSelection() {
        Fixture f;
        RecorderProject project;
        project.canvas.shadowStrength = 0;
        auto scene = sceneFor(project);
        const auto resources = f.screen(solid({1280, 720}, QColor(200, 200, 200)));
        const auto plain = f.render(scene, resources);
        const auto r = scene.screen.finalRect;
        auto focused = scene;
        FocusEffect effect;
        effect.dimming = .5;
        effect.blur = 0;
        focused.screen.focusEffect = FrameFocusScene{effect, {.25, .25}, 1};
        focused.layerOrder.push_back(FrameLayerRole::spotlight);
        auto image = f.render(focused, resources);
        const QPointF inside(r.x + r.width * .25, r.y + r.height * .25);
        QVERIFY(similar(at(image, inside.x(), inside.y()), at(plain, inside.x(), inside.y()), 2));
        QVERIFY(luminance(at(image, r.maxX() - 4, r.maxY() - 4)) <
                luminance(at(plain, r.maxX() - 4, r.maxY() - 4)) - 30);
        // Half progress fades the outside darkening halfway.
        focused.screen.focusEffect->progress = .5;
        const auto half = f.render(focused, resources);
        const int full = luminance(at(image, r.maxX() - 4, r.maxY() - 4)),
                  partial = luminance(at(half, r.maxX() - 4, r.maxY() - 4)),
                  none = luminance(at(plain, r.maxX() - 4, r.maxY() - 4));
        QVERIFY(partial < none && partial > full);
        auto spotlight = scene;
        spotlight.screen.mosaics = {FrameMosaicScene{{0, 0, .5, .5}, 0,
                                                     MosaicEffectStyle::spotlight, .5, .5, 1}};
        spotlight.layerOrder.push_back(FrameLayerRole::spotlight);
        image = f.render(spotlight, resources);
        QVERIFY(similar(at(image, inside.x(), inside.y()), at(plain, inside.x(), inside.y()), 2));
        // Black at 50% over linear grey: sRGB ~0.5 brightness of the base.
        const auto dimmed = at(image, r.maxX() - 6, r.maxY() - 6);
        QVERIFY(std::abs(dimmed.red() - 147) <= 4);
        // The whole base composite outside the selection dims, background too.
        QVERIFY(std::abs(at(image, 3, 3).red() - 94) <= 4);
    }
    void mosaicBlurSoftensOnlyItsRegion() {
        Fixture f;
        RecorderProject project;
        project.canvas.shadowStrength = 0;
        auto scene = sceneFor(project);
        QImage checker(1280, 720, QImage::Format_RGBA8888);
        for (int y = 0; y < 720; ++y)
            for (int x = 0; x < 1280; ++x)
                checker.setPixelColor(x, y, ((x / 24) + (y / 24)) % 2 ? Qt::white : Qt::black);
        scene.screen.mosaics = {FrameMosaicScene{{0, 0, .5, .5}, 0, MosaicEffectStyle::blur, 1, .22, 1}};
        const auto image = f.render(scene, f.screen(checker));
        const auto r = scene.screen.finalRect;
        const double cell = 24 * r.width / 1280;
        auto contrast = [&](double x, double y) {
            return std::abs(luminance(at(image, x, y)) - luminance(at(image, x + cell, y)));
        };
        const double sx = r.x + cell * 4.5, sy = r.y + cell * 4.5;
        QVERIFY(contrast(sx, sy) < 40);
        QVERIFY(contrast(r.x + r.width * .5 + cell * 4.5, r.y + r.height * .5 + cell * 4.5) > 180);
    }
    void stickersTurnClockwiseAndHideTheScreen() {
        Fixture f;
        RecorderProject project;
        project.canvas.shadowStrength = 0;
        auto scene = sceneFor(project);
        FrameStickerScene sticker;
        sticker.relativePath = "stickers/a.png";
        sticker.position = {.5, .5};
        sticker.width = .25;
        sticker.opacity = 1;
        sticker.rotationRadians = std::numbers::pi / 2;
        scene.stickers = {sticker};
        scene.layerOrder.push_back(FrameLayerRole::stickers);
        auto resources = f.screen(quadrants({1280, 720}));
        QImage art(200, 100, QImage::Format_RGBA8888);
        for (int y = 0; y < 100; ++y)
            for (int x = 0; x < 200; ++x)
                art.setPixelColor(x, y, x < 100 ? QColor(Qt::cyan) : QColor(Qt::magenta));
        resources.stickers.insert(sticker.relativePath, f.gpu.upload(art));
        auto image = f.render(scene, resources);
        const double width = 640 * .25;
        // Clockwise: the right (magenta) half turns to the bottom.
        QVERIFY(similar(at(image, 320, 180 + width / 4), Qt::magenta));
        QVERIFY(similar(at(image, 320, 180 - width / 4), Qt::cyan));
        QVERIFY(!similar(at(image, 320 + width * .4, 180), Qt::magenta, 40));
        // A sticker that hides the screen fades the screen group once.
        scene.stickers.clear();
        scene.layerOrder.removeAll(FrameLayerRole::stickers);
        scene.stickerBackdrop.screenSuppression = .5;
        image = f.render(scene, resources);
        const auto r = scene.screen.finalRect;
        const auto mixed = at(image, r.x + r.width * .25, r.y + r.height * .25);
        QVERIFY(mixed.red() > 150 && mixed.red() < 250 && mixed.green() > 60 &&
                mixed.green() < 128);
    }
    void backgroundsRenderWithoutAPreparedImage() {
        Fixture f;
        RecorderProject project;
        project.canvas.backgroundSource = {BackgroundSource::Kind::dynamicFlow, "极光流体星云"};
        auto scene = sceneFor(project);
        scene.time = 0;
        const auto resources = f.screen(quadrants({1280, 720}));
        const auto first = f.render(scene, resources, false);
        scene.time = 6;
        const auto later = f.render(scene, resources, false);
        QCOMPARE(first.pixelColor(4, 4).alpha(), 255);
        QVERIFY(first != later);
        project.canvas.backgroundSource = {};
        const auto pattern = f.render(sceneFor(project), resources, false);
        QCOMPARE(pattern.pixelColor(1, 1).alpha(), 255);
        QVERIFY(luminance(pattern.pixelColor(1, 1)) < 80);
    }
    void framePoolStaysBoundedAcrossFrames() {
        Fixture f;
        RecorderProject project;
        project.canvas.screenFrame = ScreenFrameStyle::browserDark;
        auto scene = sceneFor(project);
        const auto resources = f.screen(quadrants({1280, 720}));
        f.render(scene, resources);
        const auto pooled = f.gpu.pooledSurfaceCount();
        const auto masks = f.renderer.cachedMaskCount();
        for (int i = 0; i < 20; ++i)
            f.render(scene, resources);
        QCOMPARE(f.gpu.pooledSurfaceCount(), pooled);
        QCOMPARE(f.renderer.cachedMaskCount(), masks);
        QVERIFY(f.renderer.cachedMaskBytes() <= 64 * 1024 * 1024);
    }
    void subtitlesBurnInAndDipToBlackTransitionRenderOnGpu() {
        Fixture f;
        RecorderProject project;
        SubtitleCue cue;
        cue.timing = {0.0, 3.0};
        cue.text = QStringLiteral("Hello DogSC 字幕");
        project.timeline.subtitleCues.push_back(cue);
        SubtitleStyle st;
        st.fontScale = 0.08;
        st.bottomMargin = 0.08;
        st.textColor = HexColor{0xFDE047};
        st.backgroundColor = HexColor{0x111111};
        st.backgroundOpacity = 0.92;
        st.entrance = SubtitleEntrance::none;
        project.timeline.subtitleStyle = st;

        const auto resources = f.screen(quadrants({1280, 720}));
        FrameSceneRequest req;
        req.time = 1.0;
        req.outputDuration = 4.0;
        req.canvasSize = {640, 360};
        const FrameScene withSub = evaluateFrameScene(project, req);
        QCOMPARE(withSub.subtitles.size(), 1);
        QVERIFY(withSub.layerOrder.contains(FrameLayerRole::subtitles));

        RecorderProject plain = project;
        plain.timeline.subtitleCues.clear();
        const FrameScene withoutSub = evaluateFrameScene(plain, req);

        const QImage imgWith = f.render(withSub, resources);
        const QImage imgWithout = f.render(withoutSub, resources);
        // Bottom center subtitle area must differ significantly when subtitle is burned in.
        int diffPixels = 0;
        for (int y = 260; y < 350; ++y) {
            for (int x = 160; x < 480; ++x) {
                if (imgWith.pixelColor(x, y) != imgWithout.pixelColor(x, y))
                    ++diffPixels;
            }
        }
        QVERIFY(diffPixels > 400);

        // Dip-to-black transition darkens the frame smoothly and reaches black at 1.0.
        FrameScene halfDip = withoutSub;
        halfDip.transitionFadeBlack = 0.5;
        const QImage imgHalfDip = f.render(halfDip, resources);
        QVERIFY(luminance(at(imgHalfDip, 320, 180)) < luminance(at(imgWithout, 320, 180)) - 10.0);

        FrameScene dipped = withoutSub;
        dipped.transitionFadeBlack = 1.0;
        const QImage imgDipped = f.render(dipped, resources);
        QVERIFY(luminance(at(imgDipped, 320, 180)) < 2.0);
    }

    void motionGraphicsAnimationsRenderOnGpu() {
        Fixture f;
        RecorderProject plain;
        const auto resources = f.screen(quadrants({1280, 720}));
        FrameSceneRequest req;
        req.time = 1.5;
        req.outputDuration = 4.0;
        req.canvasSize = {640, 360};
        const QImage baseImg = f.render(evaluateFrameScene(plain, req), resources);

        for (const auto tmpl : {AnimationTemplate::lowerThird, AnimationTemplate::stepCounter,
                                AnimationTemplate::headline, AnimationTemplate::calloutBadge,
                                AnimationTemplate::quoteCard}) {
            RecorderProject withAnim = plain;
            AnimationClip clip;
            clip.timing = {0.0, 4.0};
            clip.templateKind = tmpl;
            clip.title = QStringLiteral("DogSC 动效卡片");
            clip.subtitle = QStringLiteral("GPU 实时合成");
            clip.badgeText = QStringLiteral("01");
            clip.position = {0.5, 0.5};
            clip.width = 0.55;
            withAnim.timeline.animationClips.push_back(clip);

            const FrameScene scene = evaluateFrameScene(withAnim, req);
            QCOMPARE(scene.animations.size(), 1);
            const QImage rendered = f.render(scene, resources);
            int diff = 0;
            for (int y = 90; y < 270; ++y) {
                for (int x = 100; x < 540; ++x) {
                    if (rendered.pixelColor(x, y) != baseImg.pixelColor(x, y))
                        ++diff;
                }
            }
            QVERIFY2(diff > 1500, qPrintable(QString("Template %1 diff=%2").arg(int(tmpl)).arg(diff)));
        }

        // Custom HTML motion graphic via WebView2 (or graceful fallback card if runtime absent).
        RecorderProject htmlProj = plain;
        AnimationClip htmlClip;
        htmlClip.timing = {0.0, 4.0};
        htmlClip.templateKind = AnimationTemplate::customHtml;
        htmlClip.title = QStringLiteral("WebView2 动态卡片");
        htmlClip.subtitle = QStringLiteral("透明背景渲染验证");
        htmlClip.htmlSource = WebView2HtmlRenderer::defaultSampleHtml(htmlClip.title, htmlClip.subtitle);
        htmlClip.position = {0.5, 0.5};
        htmlClip.width = 0.55;
        htmlProj.timeline.animationClips.push_back(htmlClip);
        const QImage htmlRendered = f.render(evaluateFrameScene(htmlProj, req), resources);
        int htmlDiff = 0;
        for (int y = 90; y < 270; ++y) {
            for (int x = 100; x < 540; ++x) {
                if (htmlRendered.pixelColor(x, y) != baseImg.pixelColor(x, y))
                    ++htmlDiff;
            }
        }
        QVERIFY2(htmlDiff > 1500, qPrintable(QString("CustomHtml diff=%1").arg(htmlDiff)));
        if (WebView2HtmlRenderer::isRuntimeAvailable() && !qEnvironmentVariableIsSet("DOGSC_SKIP_CAPTURE_TEST")) {
            const QImage direct =
                WebView2HtmlRenderer::shared().render(htmlClip.htmlSource, 320, 120, 1.5, 1.0, 4.0);
            QVERIFY2(!direct.isNull(),
                     qPrintable(QStringLiteral("WebView2 render failed: %1")
                                    .arg(WebView2HtmlRenderer::shared().lastError())));
            QCOMPARE(direct.width(), 320);
            QCOMPARE(direct.height(), 120);
            // Corner pixel outside rounded card must remain transparent (alpha == 0).
            QCOMPARE(direct.pixelColor(0, 0).alpha(), 0);
            // Center pixel inside card must be visible (alpha > 200).
            QVERIFY(direct.pixelColor(160, 60).alpha() > 200);
        }
        WebView2HtmlRenderer::shared().shutdown();
    }

    void phase9TitleArtworkAndWebView2LruCacheContract() {
        // 1. TitleArtworkRenderer: 5 presets, transparent corners, opaque glyph pixels, semi-transparent glyph-shaped shadow halo.
        const auto presets = TitleArtworkRenderer::builtInPresets();
        QCOMPARE(presets.size(), 5);

        EditableTitleSpec spec = TitleArtworkRenderer::defaultSpecForPreset(
            QStringLiteral("clean"), QStringLiteral("DogSC Title"));
        spec.subtitle = QStringLiteral("Glyph Shadow");
        spec.glyphShadowEnabled = true;
        spec.glyphShadowRadius = 18.0;
        spec.glyphShadowOpacity = 0.65;
        spec.backgroundOpacity = 0.0;

        const QImage titleImg = TitleArtworkRenderer::render(spec, 960);
        QVERIFY(!titleImg.isNull());
        QCOMPARE(titleImg.format(), QImage::Format_ARGB32_Premultiplied);
        QVERIFY(titleImg.width() > 64 && titleImg.height() > 32);
        // Transparent corners confirm no rectangular background box.
        QCOMPARE(titleImg.pixelColor(0, 0).alpha(), 0);
        QCOMPARE(titleImg.pixelColor(titleImg.width() - 1, 0).alpha(), 0);
        QCOMPARE(titleImg.pixelColor(0, titleImg.height() - 1).alpha(), 0);
        QCOMPARE(titleImg.pixelColor(titleImg.width() - 1, titleImg.height() - 1).alpha(), 0);

        int opaquePixels = 0;
        int softShadowPixels = 0;
        for (int y = 0; y < titleImg.height(); ++y) {
            for (int x = 0; x < titleImg.width(); ++x) {
                const int a = titleImg.pixelColor(x, y).alpha();
                if (a >= 220)
                    ++opaquePixels;
                else if (a > 5 && a < 180)
                    ++softShadowPixels;
            }
        }
        QVERIFY2(opaquePixels > 200, qPrintable(QStringLiteral("opaque=%1").arg(opaquePixels)));
        QVERIFY2(softShadowPixels > 200,
                 qPrintable(QStringLiteral("softShadow=%1").arg(softShadowPixels)));

        // Portable PNG write.
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString pngPath = tempDir.filePath(QStringLiteral("media/titles/test_title.png"));
        QVERIFY(TitleArtworkRenderer::writePng(spec, pngPath, 640));
        QImage reloaded(pngPath);
        QVERIFY(!reloaded.isNull());
        QCOMPARE(reloaded.pixelColor(0, 0).alpha(), 0);

        // 2. WebView2HtmlRenderer: DogSCMotion.js runtime injection + thread-safe LRU frame cache.
        const QString rawHtml = QStringLiteral(
            "<!doctype html><html><head><title>t</title></head><body><div>hi</div></body></html>");
        const QString injected = WebView2HtmlRenderer::injectMotionRuntime(rawHtml);
        QVERIFY(injected.contains(QStringLiteral("DogSCMotion")));
        QVERIFY(injected.contains(QStringLiteral("__setClock")));
        // Idempotent injection.
        QCOMPARE(WebView2HtmlRenderer::injectMotionRuntime(injected), injected);

        const QString k1 = WebView2HtmlRenderer::makeCacheKey(rawHtml, 320, 180, 1.001, 60.0);
        const QString k1SameBucket = WebView2HtmlRenderer::makeCacheKey(rawHtml, 320, 180, 1.005, 60.0);
        const QString k2 = WebView2HtmlRenderer::makeCacheKey(rawHtml, 320, 180, 1.500, 60.0);
        QCOMPARE(k1, k1SameBucket);
        QVERIFY(k1 != k2);

        auto &renderer = WebView2HtmlRenderer::shared();
        renderer.clearCache();
        const size_t imgBytes = static_cast<size_t>(64 * 64 * 4);
        renderer.setMaxCacheBytes(imgBytes * 2 + 64); // fits 2 entries, 3rd evicts LRU

        QImage f1(64, 64, QImage::Format_ARGB32_Premultiplied);
        f1.fill(Qt::red);
        QImage f2(64, 64, QImage::Format_ARGB32_Premultiplied);
        f2.fill(Qt::green);
        QImage f3(64, 64, QImage::Format_ARGB32_Premultiplied);
        f3.fill(Qt::blue);

        renderer.putCachedFrame(QStringLiteral("k1"), f1);
        renderer.putCachedFrame(QStringLiteral("k2"), f2);
        // Touch k1 so k2 becomes least-recently used.
        QVERIFY(!renderer.getCachedFrame(QStringLiteral("k1")).isNull());
        renderer.putCachedFrame(QStringLiteral("k3"), f3);

        QVERIFY(!renderer.getCachedFrame(QStringLiteral("k1")).isNull());
        QVERIFY(renderer.getCachedFrame(QStringLiteral("k2")).isNull());
        QVERIFY(!renderer.getCachedFrame(QStringLiteral("k3")).isNull());
        const auto stats = renderer.cacheStats();
        QCOMPARE(stats.entries, static_cast<size_t>(2));
        QVERIFY(stats.hits >= 3);
        QVERIFY(stats.misses >= 1);
        QVERIFY(stats.evictions >= 1);

        renderer.clearCache();
        renderer.setMaxCacheBytes(96 * 1024 * 1024);
        QCOMPARE(renderer.cacheStats().entries, static_cast<size_t>(0));
    }
};
int main(int argc, char **argv) {
    // The native platform provides the system fonts used by screen chrome.
    QGuiApplication app(argc, argv);
    FrameRenderTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "FrameRenderTests.moc"
