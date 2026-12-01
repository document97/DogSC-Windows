// Ports DogSCApp/FirstUseTour.swift & FirstUseTourHighlight.swift.
// Copyright (c) 2026 神烦老狗. MIT; see LICENSE.
#include "FirstUseTourController.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace dogsc {
namespace {

QString sideToString(FirstUseTourStep::Side side) {
    switch (side) {
    case FirstUseTourStep::Side::below: return QStringLiteral("below");
    case FirstUseTourStep::Side::above: return QStringLiteral("above");
    case FirstUseTourStep::Side::left: return QStringLiteral("left");
    case FirstUseTourStep::Side::right: return QStringLiteral("right");
    }
    return QStringLiteral("below");
}

} // namespace

QString FirstUseTourController::preferenceKeyFor(Kind kind) {
    return kind == Kind::recorder ? QStringLiteral("onboarding.tour.recorder.completed")
                                  : QStringLiteral("onboarding.tour.editor.completed");
}

QVector<FirstUseTourStep> FirstUseTourController::stepsFor(Kind kind) {
    using S = FirstUseTourStep::Side;
    if (kind == Kind::recorder) {
        return {
            {QStringLiteral("recorder.source"), QStringLiteral("选择录制范围"),
             QStringLiteral("录整个屏幕、一个窗口，或自己框选区域。"), QStringLiteral("crop"),
             S::below},
            {QStringLiteral("recorder.inputs"), QStringLiteral("按需开启声音与摄像头"),
             QStringLiteral("在这里选择麦克风、摄像头和系统声音。只开启这次录制需要的输入。"),
             QStringLiteral("microphone"), S::below},
            {QStringLiteral("recorder.save"), QStringLiteral("设置保存位置"),
             QStringLiteral("选择项目位置、格式和画质。已有项目也可以从这里打开，继续编辑。"),
             QStringLiteral("folder"), S::below},
        };
    }
    return {
        {QStringLiteral("editor.tools"), QStringLiteral("从这里选择要调整的内容"),
         QStringLiteral("画面、运镜、光标、摄像头与声音，各自的设置都从顶部页签进入。"),
         QStringLiteral("sliders"), S::left},
        {QStringLiteral("editor.inspector"), QStringLiteral("调整画面外观"),
         QStringLiteral("右侧显示当前选项的详细设置。背景、布局与样机的变化会实时显示在预览中。"),
         QStringLiteral("window"), S::left},
        {QStringLiteral("editor.timeline"), QStringLiteral("在时间线上剪辑"),
         QStringLiteral("移动播放指针定位内容，拖动片段边缘调整长度。吸附和预览可以在时间线上方开关。"),
         QStringLiteral("film"), S::above},
        {QStringLiteral("editor.export"), QStringLiteral("完成后导出"),
         QStringLiteral("从这里选择导出格式和画质，生成成片。项目会继续保留，方便回来修改。"),
         QStringLiteral("share"), S::below},
    };
}

QRectF FirstUseTourController::cardFrame(QRectF target, QSizeF size, QRectF visible,
                                         FirstUseTourStep::Side side) {
    constexpr double gap = 24.0;
    const QRectF below(target.center().x() - size.width() * 0.5, target.bottom() + gap,
                       size.width(), size.height());
    const QRectF above(target.center().x() - size.width() * 0.5, target.top() - gap - size.height(),
                       size.width(), size.height());
    const QRectF left(target.left() - gap - size.width(),
                      target.center().y() - size.height() * 0.5, size.width(), size.height());
    const QRectF right(target.right() + gap, target.center().y() - size.height() * 0.5,
                       size.width(), size.height());

    std::array<QRectF, 4> candidates;
    switch (side) {
    case FirstUseTourStep::Side::below: candidates = {below, above, left, right}; break;
    case FirstUseTourStep::Side::above: candidates = {above, below, left, right}; break;
    case FirstUseTourStep::Side::left: candidates = {left, right, above, below}; break;
    case FirstUseTourStep::Side::right: candidates = {right, left, above, below}; break;
    }

    const double maxX = std::max(visible.right() - size.width(), visible.left());
    const double maxY = std::max(visible.bottom() - size.height(), visible.top());
    for (const auto &cand : candidates) {
        const QRectF clamped(std::round(std::clamp(cand.left(), visible.left(), maxX)),
                             std::round(std::clamp(cand.top(), visible.top(), maxY)),
                             std::round(size.width()), std::round(size.height()));
        if (!clamped.intersects(target))
            return clamped;
    }
    return QRectF(std::round(std::clamp(visible.center().x() - size.width() * 0.5, visible.left(),
                                        maxX)),
                  std::round(visible.top()), std::round(size.width()), std::round(size.height()));
}

FirstUseTourController::FirstUseTourController(Kind kind, QSettings *settings, QObject *parent)
    : QObject(parent), m_kind(kind), m_settings(settings), m_steps(stepsFor(kind)) {
    if (m_settings)
        m_completed = m_settings->value(preferenceKeyFor(m_kind), false).toBool();
}

bool FirstUseTourController::isActive() const {
    return m_hostReady && !m_completed && !m_suspended && !m_steps.isEmpty();
}

QVariantMap FirstUseTourController::currentStep() const {
    if (m_steps.isEmpty() || m_stepIndex < 0 || m_stepIndex >= m_steps.size())
        return {};
    const auto &s = m_steps[m_stepIndex];
    return QVariantMap{
        {QStringLiteral("target"), s.target},
        {QStringLiteral("title"), s.title},
        {QStringLiteral("detail"), s.detail},
        {QStringLiteral("symbol"), s.symbol},
        {QStringLiteral("side"), sideToString(s.side)},
        {QStringLiteral("isLast"), m_stepIndex == m_steps.size() - 1},
    };
}

void FirstUseTourController::setHostReady(bool ready) {
    if (m_hostReady == ready)
        return;
    m_hostReady = ready;
    emit stateChanged();
}

void FirstUseTourController::suspend() {
    if (m_suspended)
        return;
    m_suspended = true;
    emit stateChanged();
}

void FirstUseTourController::resume() {
    if (!m_suspended)
        return;
    m_suspended = false;
    emit stateChanged();
}

void FirstUseTourController::next() {
    if (m_stepIndex + 1 >= m_steps.size()) {
        finish();
        return;
    }
    ++m_stepIndex;
    emit stateChanged();
}

void FirstUseTourController::previous() {
    if (m_stepIndex <= 0)
        return;
    --m_stepIndex;
    emit stateChanged();
}

void FirstUseTourController::skip() {
    finish();
}

void FirstUseTourController::replay() {
    m_completed = false;
    m_suspended = false;
    m_stepIndex = 0;
    if (m_settings)
        m_settings->setValue(preferenceKeyFor(m_kind), false);
    emit stateChanged();
}

void FirstUseTourController::finish() {
    m_completed = true;
    m_suspended = false;
    if (m_settings)
        m_settings->setValue(preferenceKeyFor(m_kind), true);
    emit stateChanged();
}

QVariantMap FirstUseTourController::computeCardFrame(double tx, double ty, double tw, double th,
                                                     double cardW, double cardH, double viewW,
                                                     double viewH) const {
    const auto side = (m_stepIndex >= 0 && m_stepIndex < m_steps.size())
                          ? m_steps[m_stepIndex].side
                          : FirstUseTourStep::Side::below;
    const QRectF visible(14.0, 14.0, std::max(viewW - 28.0, cardW),
                         std::max(viewH - 28.0, cardH));
    const QRectF rect = cardFrame(QRectF(tx, ty, tw, th), QSizeF(cardW, cardH), visible, side);
    return QVariantMap{
        {QStringLiteral("x"), rect.x()},
        {QStringLiteral("y"), rect.y()},
        {QStringLiteral("width"), rect.width()},
        {QStringLiteral("height"), rect.height()},
    };
}

} // namespace dogsc
