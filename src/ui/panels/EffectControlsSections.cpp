#include "ui/panels/EffectControlsPanel.hpp"

#include "core/KaraokeFxEngine.hpp"
#include "core/KeyframeEngine.hpp"

#include <QEnterEvent>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace aegicut::ui {

// ---------------- KeyframeStopwatchButton ----------------

KeyframeStopwatchButton::KeyframeStopwatchButton(QWidget* parent)
    : QPushButton(parent) {
    setCheckable(true);
    setFixedSize(22, 22);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::NoFocus);
    setFlat(true);
}

void KeyframeStopwatchButton::setStopwatchState(KeyframeButtonState state) {
    const bool checked = (state != KeyframeButtonState::Inactive);
    const bool changed = (m_state != state) || (isChecked() != checked);
    m_state = state;
    {
        const QSignalBlocker b(this);
        setChecked(checked);
    }
    if (changed) {
        update();
    }
}

void KeyframeStopwatchButton::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    if (isEnabled() && (m_hovered || isDown())) {
        p.setPen(Qt::NoPen);
        p.setBrush(isDown() ? QColor(34, 38, 48) : QColor(42, 46, 58));
        p.drawRoundedRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0), 3.0, 3.0);
    }

    const QPointF c(static_cast<qreal>(width()) * 0.5, static_cast<qreal>(height()) * 0.5);
    constexpr qreal r = 5.2;
    QPolygonF diamond;
    diamond << QPointF(c.x(), c.y() - r)
            << QPointF(c.x() + r, c.y())
            << QPointF(c.x(), c.y() + r)
            << QPointF(c.x() - r, c.y());

    if (!isEnabled()) {
        p.setPen(QPen(QColor(74, 79, 94), 1.3));
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(diamond);
        return;
    }

    switch (m_state) {
        case KeyframeButtonState::AtKeyframe:
            p.setPen(QPen(QColor(255, 228, 140), 1.4));
            p.setBrush(QColor(255, 178, 36));
            break;
        case KeyframeButtonState::Animated:
            p.setPen(QPen(QColor(77, 166, 255), 1.6));
            p.setBrush(QColor(59, 142, 234, 52));
            break;
        case KeyframeButtonState::Inactive:
        default:
            p.setPen(QPen(m_hovered ? QColor(172, 180, 200) : QColor(112, 118, 136), 1.3));
            p.setBrush(Qt::NoBrush);
            break;
    }
    p.drawPolygon(diamond);
}

void KeyframeStopwatchButton::enterEvent(QEnterEvent* event) {
    m_hovered = true;
    update();
    QPushButton::enterEvent(event);
}

void KeyframeStopwatchButton::leaveEvent(QEvent* event) {
    m_hovered = false;
    update();
    QPushButton::leaveEvent(event);
}

// ---------------- KeyframeTrackStrip ----------------

KeyframeTrackStrip::KeyframeTrackStrip(QWidget* parent)
    : QWidget(parent) {
    setFixedHeight(30);
    setMouseTracking(true);
    setToolTip(QStringLiteral("Keyframe Timeline • Click diamond to select, drag to retime, double-click to add keyframe"));
}

void KeyframeTrackStrip::setTrackData(const std::vector<core::KeyframePoint>& points, int64_t durationMs, int selectedIdx) {
    m_points = points;
    m_durationMs = std::max<int64_t>(100, durationMs);
    m_selectedIdx = selectedIdx;
    update();
}

void KeyframeTrackStrip::setRelativePlayheadMs(int64_t relMs) {
    if (m_relPlayheadMs != relMs) {
        m_relPlayheadMs = relMs;
        update();
    }
}

int KeyframeTrackStrip::msToX(int64_t ms) const noexcept {
    constexpr int kPad = 8;
    const int span = std::max(1, width() - kPad * 2);
    const double frac = std::clamp(static_cast<double>(ms) / static_cast<double>(std::max<int64_t>(100, m_durationMs)), 0.0, 1.0);
    return kPad + static_cast<int>(std::lround(frac * static_cast<double>(span)));
}

int64_t KeyframeTrackStrip::xToMs(int x) const noexcept {
    constexpr int kPad = 8;
    const int span = std::max(1, width() - kPad * 2);
    const double frac = std::clamp(static_cast<double>(x - kPad) / static_cast<double>(span), 0.0, 1.0);
    return static_cast<int64_t>(std::llround(frac * static_cast<double>(std::max<int64_t>(100, m_durationMs))));
}

int KeyframeTrackStrip::hitTestPoint(const QPoint& pos) const noexcept {
    int best = -1;
    int bestDist = 9;
    for (size_t i = 0; i < m_points.size(); ++i) {
        const int px = msToX(m_points[i].timeMs);
        const int d = std::abs(pos.x() - px);
        if (d < bestDist) {
            bestDist = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

void KeyframeTrackStrip::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.fillRect(rect(), QColor(15, 17, 22));
    p.setPen(QColor(40, 44, 56));
    p.drawRect(rect().adjusted(0, 0, -1, -1));

    const int midY = height() / 2;
    p.setPen(QColor(46, 52, 68));
    p.drawLine(8, midY, width() - 8, midY);

    // Connecting line between first and last keyframe
    if (m_points.size() >= 2) {
        const int xFirst = msToX(m_points.front().timeMs);
        const int xLast = msToX(m_points.back().timeMs);
        p.setPen(QPen(QColor(59, 142, 234, 180), 2.0));
        p.drawLine(xFirst, midY, xLast, midY);
    }

    // Playhead indicator
    if (m_relPlayheadMs >= 0 && m_relPlayheadMs <= m_durationMs) {
        const int phX = msToX(m_relPlayheadMs);
        p.setPen(QPen(QColor(255, 178, 36, 180), 1.0));
        p.drawLine(phX, 2, phX, height() - 2);
    }

    // Keyframe diamonds
    for (size_t i = 0; i < m_points.size(); ++i) {
        const int64_t tMs = (m_dragIdx == static_cast<int>(i)) ? m_dragPreviewMs : m_points[i].timeMs;
        const int px = msToX(tMs);
        const bool sel = (static_cast<int>(i) == m_selectedIdx);
        const double r = sel ? 6.0 : 5.0;
        QPolygonF diamond;
        diamond << QPointF(px, midY - r)
                << QPointF(px + r, midY)
                << QPointF(px, midY + r)
                << QPointF(px - r, midY);
        p.setPen(QPen(sel ? QColor(255, 228, 140) : QColor(120, 180, 245), 1.4));
        p.setBrush(sel ? QColor(255, 178, 36) : QColor(42, 86, 142));
        p.drawPolygon(diamond);
    }
}

void KeyframeTrackStrip::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    const int hit = hitTestPoint(event->position().toPoint());
    if (hit >= 0) {
        m_selectedIdx = hit;
        m_dragIdx = hit;
        m_dragPreviewMs = m_points[static_cast<size_t>(hit)].timeMs;
        setCursor(Qt::SizeHorCursor);
        emit keyframeSelected(hit);
        update();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void KeyframeTrackStrip::mouseMoveEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();
    if (m_dragIdx >= 0) {
        m_dragPreviewMs = xToMs(pos.x());
        emit keyframeMoved(m_dragIdx, m_dragPreviewMs, false);
        update();
        event->accept();
        return;
    }
    setCursor(hitTestPoint(pos) >= 0 ? Qt::SizeHorCursor : Qt::PointingHandCursor);
}

void KeyframeTrackStrip::mouseReleaseEvent(QMouseEvent* event) {
    if (m_dragIdx >= 0 && event->button() == Qt::LeftButton) {
        const int idx = m_dragIdx;
        const int64_t finalMs = m_dragPreviewMs;
        m_dragIdx = -1;
        setCursor(Qt::ArrowCursor);
        emit keyframeMoved(idx, finalMs, true);
        update();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void KeyframeTrackStrip::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        emit keyframeAddRequested(xToMs(event->position().toPoint().x()));
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

// ---------------- KeyframeCurvePreview ----------------

KeyframeCurvePreview::KeyframeCurvePreview(QWidget* parent)
    : QWidget(parent) {
    setFixedHeight(44);
    setMinimumWidth(64);
}

void KeyframeCurvePreview::setCurve(core::KeyframeEasing easing, double accel) {
    m_easing = easing;
    m_accel = accel;
    update();
}

void KeyframeCurvePreview::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.fillRect(rect(), QColor(14, 16, 21));
    p.setPen(QColor(38, 42, 54));
    p.drawRect(rect().adjusted(0, 0, -1, -1));

    const QRectF area = QRectF(rect()).adjusted(6.0, 7.0, -6.0, -7.0);
    // Subtle linear baseline reference
    p.setPen(QPen(QColor(56, 62, 78, 120), 1.0, Qt::DashLine));
    p.drawLine(area.bottomLeft(), area.topRight());

    QPainterPath path;
    constexpr int kSamples = 32;
    for (int i = 0; i <= kSamples; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(kSamples);
        const double yNorm = std::clamp(core::evaluateEasing(m_easing, t, m_accel), -0.15, 1.20);
        const double x = area.left() + t * area.width();
        const double y = area.bottom() - (yNorm / 1.15) * area.height();
        if (i == 0) path.moveTo(x, y);
        else path.lineTo(x, y);
    }
    p.setPen(QPen(QColor(255, 178, 36), 1.8));
    p.drawPath(path);
}

void EffectControlsPanel::buildTypographySection(QWidget* container, QVBoxLayout* root) {
    // 1. Typography Section (Collapsible NLE disclosure)
    m_typoSection = new CollapsibleSection(QStringLiteral("Typography"), true, container);
    auto* typoBody = new QWidget(m_typoSection);
    auto* typoForm = new QFormLayout(typoBody);
    typoForm->setContentsMargins(8, 6, 8, 8);
    typoForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    typoForm->setHorizontalSpacing(8);
    typoForm->setVerticalSpacing(5);

    m_fontCombo = new QFontComboBox(typoBody);
    m_fontCombo->setEditable(true);
    m_fontCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_fontCombo->setMinimumContentsLength(10);
    m_fontCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    installWheelScrollGuard(m_fontCombo);
    typoForm->addRow(QStringLiteral("Font"), m_fontCombo);

    auto* sizeStyleRow = new QHBoxLayout();
    sizeStyleRow->setSpacing(3);
    auto* fontSizeScrub = new ScrubDoubleSpinBox(typoBody);
    fontSizeScrub->setScrubSensitivity(0.4);
    m_fontSize = fontSizeScrub;
    m_fontSize->setRange(4.0, 400.0);
    m_fontSize->setDecimals(1);
    m_fontSize->setValue(48.0);
    m_fontSize->setToolTip(QStringLiteral("Font Size (\\fs) — drag horizontally to scrub, click to type"));

    auto makeFmtBtn = [&](const QString& text, const QString& tip) {
        auto* b = new QPushButton(text, typoBody);
        b->setCheckable(true);
        b->setProperty("compact", true);
        b->setFixedSize(24, 22);
        b->setToolTip(tip);
        return b;
    };
    m_boldBtn = makeFmtBtn(QStringLiteral("B"), QStringLiteral("Bold (\\b1 / \\b0)"));
    m_italicBtn = makeFmtBtn(QStringLiteral("I"), QStringLiteral("Italic (\\i1 / \\i0)"));
    m_underlineBtn = makeFmtBtn(QStringLiteral("U"), QStringLiteral("Underline (\\u1 / \\u0)"));
    m_strikeBtn = makeFmtBtn(QStringLiteral("S"), QStringLiteral("Strikeout (\\s1 / \\s0)"));

    sizeStyleRow->addWidget(m_fontSize, 1);
    sizeStyleRow->addWidget(m_boldBtn);
    sizeStyleRow->addWidget(m_italicBtn);
    sizeStyleRow->addWidget(m_underlineBtn);
    sizeStyleRow->addWidget(m_strikeBtn);
    typoForm->addRow(QStringLiteral("Size"), sizeStyleRow);

    auto* spacingScrub = new ScrubDoubleSpinBox(typoBody);
    spacingScrub->setScrubSensitivity(0.2);
    m_spacing = spacingScrub;
    m_spacing->setRange(-20.0, 100.0);
    m_spacing->setDecimals(1);
    m_spacing->setSuffix(QStringLiteral(" px"));
    m_spacing->setValue(0.0);
    m_spacing->setToolTip(QStringLiteral("Letter Tracking / Spacing (\\fsp) — drag to scrub"));
    typoForm->addRow(QStringLiteral("Track"), m_spacing);

    m_typoSection->setContentWidget(typoBody);
    root->addWidget(m_typoSection);
}

void EffectControlsPanel::buildAppearanceSection(QWidget* container, QVBoxLayout* root) {
    // 2. Appearance, Colors & Opacity Section
    m_appearanceSection = new CollapsibleSection(QStringLiteral("Appearance"), true, container);
    auto* appBody = new QWidget(m_appearanceSection);
    auto* appVBox = new QVBoxLayout(appBody);
    appVBox->setContentsMargins(8, 6, 8, 8);
    appVBox->setSpacing(6);

    auto* colorGrid = new QGridLayout();
    colorGrid->setSpacing(4);

    m_primaryColorBtn = new ColorSwatchButton(QStringLiteral("Fill"), appBody);
    m_primaryColorBtn->setToolTip(QStringLiteral("Primary / Fill Color (\\1c)"));
    m_secondaryColorBtn = new ColorSwatchButton(QStringLiteral("Secondary"), appBody);
    m_secondaryColorBtn->setToolTip(QStringLiteral("Secondary / Karaoke Fill Color (\\2c)"));
    m_outlineColorBtn = new ColorSwatchButton(QStringLiteral("Stroke"), appBody);
    m_outlineColorBtn->setToolTip(QStringLiteral("Outline / Border Color (\\3c)"));
    m_shadowColorBtn = new ColorSwatchButton(QStringLiteral("Shadow"), appBody);
    m_shadowColorBtn->setToolTip(QStringLiteral("Shadow Color (\\4c)"));

    colorGrid->addWidget(m_primaryColorBtn, 0, 0);
    colorGrid->addWidget(m_secondaryColorBtn, 0, 1);
    colorGrid->addWidget(m_outlineColorBtn, 1, 0);
    colorGrid->addWidget(m_shadowColorBtn, 1, 1);
    appVBox->addLayout(colorGrid);

    auto* appearanceForm = new QFormLayout();
    appearanceForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    appearanceForm->setHorizontalSpacing(8);
    appearanceForm->setVerticalSpacing(5);

    auto* opacityRow = new QHBoxLayout();
    opacityRow->setSpacing(5);
    m_opacitySlider = new QSlider(Qt::Horizontal, appBody);
    m_opacitySlider->setRange(0, 100);
    m_opacitySlider->setValue(100);
    installWheelScrollGuard(m_opacitySlider);
    auto* opacityScrub = new ScrubSpinBox(appBody);
    opacityScrub->setScrubSensitivity(0.5);
    m_opacitySpin = opacityScrub;
    m_opacitySpin->setRange(0, 100);
    m_opacitySpin->setSuffix(QStringLiteral("%"));
    m_opacitySpin->setValue(100);
    m_opacitySpin->setFixedWidth(54);
    m_opacitySpin->setToolTip(QStringLiteral("Overall Opacity mapped to ASS \\alpha"));
    m_kfOpacityStopwatch = new KeyframeStopwatchButton(appBody);
    m_kfOpacityStopwatch->setToolTip(QStringLiteral("Opacity Keyframe — click to add/toggle keyframe at playhead"));
    connect(m_kfOpacityStopwatch, &QPushButton::clicked, this, [this]() {
        triggerStopwatchForProperty(core::KeyframeProperty::Opacity, false);
    });
    opacityRow->addWidget(m_opacitySlider, 1);
    opacityRow->addWidget(m_opacitySpin);
    opacityRow->addWidget(m_kfOpacityStopwatch);
    appearanceForm->addRow(QStringLiteral("Opacity"), opacityRow);

    auto* strokeShadowRow = new QHBoxLayout();
    strokeShadowRow->setSpacing(4);
    auto* borderScrub = new ScrubDoubleSpinBox(appBody);
    borderScrub->setScrubSensitivity(0.1);
    m_border = borderScrub;
    m_border->setRange(0.0, 50.0);
    m_border->setDecimals(2);
    m_border->setPrefix(QStringLiteral("B "));
    m_border->setValue(2.0);
    m_border->setToolTip(QStringLiteral("Outline / Stroke Width (\\bord) — drag to scrub"));

    auto* shadowScrub = new ScrubDoubleSpinBox(appBody);
    shadowScrub->setScrubSensitivity(0.1);
    m_shadow = shadowScrub;
    m_shadow->setRange(0.0, 50.0);
    m_shadow->setDecimals(2);
    m_shadow->setPrefix(QStringLiteral("S "));
    m_shadow->setValue(2.0);
    m_shadow->setToolTip(QStringLiteral("Drop Shadow Depth (\\shad) — drag to scrub"));
    strokeShadowRow->addWidget(m_border);
    strokeShadowRow->addWidget(m_shadow);
    appearanceForm->addRow(QStringLiteral("Edge"), strokeShadowRow);

    auto* blurScrub = new ScrubDoubleSpinBox(appBody);
    blurScrub->setScrubSensitivity(0.1);
    m_blur = blurScrub;
    m_blur->setRange(0.0, 30.0);
    m_blur->setDecimals(2);
    m_blur->setSingleStep(0.5);
    m_blur->setValue(0.0);
    m_blur->setToolTip(QStringLiteral("Gaussian Edge Blur (\\blur) — drag to scrub"));
    appearanceForm->addRow(QStringLiteral("Blur"), m_blur);

    appVBox->addLayout(appearanceForm);
    m_appearanceSection->setContentWidget(appBody);
    root->addWidget(m_appearanceSection);
}

void EffectControlsPanel::buildTransformSection(QWidget* container, QVBoxLayout* root) {
    // 3. Transform & Alignment Section
    m_transformSection = new CollapsibleSection(QStringLiteral("Transform & Anchor"), true, container);
    auto* transformBody = new QWidget(m_transformSection);
    auto* transformVBox = new QVBoxLayout(transformBody);
    transformVBox->setContentsMargins(8, 6, 8, 8);
    transformVBox->setSpacing(6);

    auto* transformForm = new QFormLayout();
    transformForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    transformForm->setHorizontalSpacing(8);
    transformForm->setVerticalSpacing(5);

    m_posEnabled = new QCheckBox(QStringLiteral("Override \\pos"), transformBody);
    transformForm->addRow(QString(), m_posEnabled);

    auto* posRow = new QHBoxLayout();
    posRow->setSpacing(4);
    auto* posXScrub = new ScrubDoubleSpinBox(transformBody);
    posXScrub->setScrubSensitivity(1.0);
    m_posX = posXScrub;
    m_posX->setRange(-4096.0, 8192.0);
    m_posX->setDecimals(1);
    m_posX->setPrefix(QStringLiteral("X "));

    auto* posYScrub = new ScrubDoubleSpinBox(transformBody);
    posYScrub->setScrubSensitivity(1.0);
    m_posY = posYScrub;
    m_posY->setRange(-4096.0, 8192.0);
    m_posY->setDecimals(1);
    m_posY->setPrefix(QStringLiteral("Y "));
    m_kfPosStopwatch = new KeyframeStopwatchButton(transformBody);
    m_kfPosStopwatch->setToolTip(QStringLiteral("Position (X & Y) Keyframe — click to add/toggle paired keyframe at playhead"));
    connect(m_kfPosStopwatch, &QPushButton::clicked, this, [this]() {
        triggerStopwatchForProperty(core::KeyframeProperty::PosX, true);
    });
    posRow->addWidget(m_posX, 1);
    posRow->addWidget(m_posY, 1);
    posRow->addWidget(m_kfPosStopwatch);
    transformForm->addRow(QStringLiteral("Position"), posRow);

    auto* scaleRow = new QHBoxLayout();
    scaleRow->setSpacing(4);
    auto* scaleXScrub = new ScrubDoubleSpinBox(transformBody);
    scaleXScrub->setScrubSensitivity(0.5);
    m_scaleX = scaleXScrub;
    m_scaleX->setRange(1.0, 1000.0);
    m_scaleX->setDecimals(1);
    m_scaleX->setSuffix(QStringLiteral("%"));
    m_scaleX->setValue(100.0);

    auto* scaleYScrub = new ScrubDoubleSpinBox(transformBody);
    scaleYScrub->setScrubSensitivity(0.5);
    m_scaleY = scaleYScrub;
    m_scaleY->setRange(1.0, 1000.0);
    m_scaleY->setDecimals(1);
    m_scaleY->setSuffix(QStringLiteral("%"));
    m_scaleY->setValue(100.0);

    m_uniformScaleBtn = new QPushButton(QStringLiteral("Link"), transformBody);
    m_uniformScaleBtn->setCheckable(true);
    m_uniformScaleBtn->setChecked(true);
    m_uniformScaleBtn->setProperty("compact", true);
    m_uniformScaleBtn->setFixedWidth(36);
    m_uniformScaleBtn->setToolTip(QStringLiteral("Uniform Scale — lock Scale X & Y ratio together (default on like Premiere)"));

    m_kfScaleStopwatch = new KeyframeStopwatchButton(transformBody);
    m_kfScaleStopwatch->setToolTip(QStringLiteral("Scale Keyframe — click to add/toggle keyframe at playhead"));
    connect(m_kfScaleStopwatch, &QPushButton::clicked, this, [this]() {
        triggerStopwatchForProperty(core::KeyframeProperty::ScaleUniform, false);
    });

    scaleRow->addWidget(m_scaleX, 1);
    scaleRow->addWidget(m_scaleY, 1);
    scaleRow->addWidget(m_uniformScaleBtn);
    scaleRow->addWidget(m_kfScaleStopwatch);
    transformForm->addRow(QStringLiteral("Scale"), scaleRow);

    auto* rotZRow = new QHBoxLayout();
    rotZRow->setSpacing(4);
    auto* rotZScrub = new ScrubDoubleSpinBox(transformBody);
    rotZScrub->setScrubSensitivity(0.5);
    m_rotZ = rotZScrub;
    m_rotZ->setRange(-360.0, 360.0);
    m_rotZ->setDecimals(1);
    m_rotZ->setSuffix(QStringLiteral("°"));
    m_kfRotStopwatch = new KeyframeStopwatchButton(transformBody);
    m_kfRotStopwatch->setToolTip(QStringLiteral("Rotation Z Keyframe — click to add/toggle keyframe at playhead"));
    connect(m_kfRotStopwatch, &QPushButton::clicked, this, [this]() {
        triggerStopwatchForProperty(core::KeyframeProperty::RotationZ, false);
    });
    rotZRow->addWidget(m_rotZ, 1);
    rotZRow->addWidget(m_kfRotStopwatch);
    transformForm->addRow(QStringLiteral("Rotate Z"), rotZRow);

    m_orgEnabled = new QCheckBox(QStringLiteral("Override \\org (Pivot)"), transformBody);
    transformForm->addRow(QString(), m_orgEnabled);

    auto* orgRow = new QHBoxLayout();
    orgRow->setSpacing(4);
    auto* orgXScrub = new ScrubDoubleSpinBox(transformBody);
    orgXScrub->setScrubSensitivity(1.0);
    m_orgX = orgXScrub;
    m_orgX->setRange(-4096.0, 8192.0);
    m_orgX->setDecimals(1);
    m_orgX->setPrefix(QStringLiteral("X "));
    auto* orgYScrub = new ScrubDoubleSpinBox(transformBody);
    orgYScrub->setScrubSensitivity(1.0);
    m_orgY = orgYScrub;
    m_orgY->setRange(-4096.0, 8192.0);
    m_orgY->setDecimals(1);
    m_orgY->setPrefix(QStringLiteral("Y "));
    orgRow->addWidget(m_orgX, 1);
    orgRow->addWidget(m_orgY, 1);
    transformForm->addRow(QStringLiteral("Pivot"), orgRow);

    transformVBox->addLayout(transformForm);

    // Compact 3x3 Alignment (\an1 .. \an9)
    auto* alignWrap = new QHBoxLayout();
    auto* alignLbl = new QLabel(QStringLiteral("Anchor"), transformBody);
    alignLbl->setObjectName(QStringLiteral("subtleLabel"));
    auto* alignGrid = new QGridLayout();
    alignGrid->setSpacing(2);
    m_alignGroup = new QButtonGroup(this);
    m_alignGroup->setExclusive(true);

    constexpr int numpad[3][3] = {
        {7, 8, 9},
        {4, 5, 6},
        {1, 2, 3}
    };
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const int an = numpad[r][c];
            auto* btn = new QPushButton(QString::number(an), transformBody);
            btn->setProperty("alignCell", true);
            btn->setCheckable(true);
            btn->setFixedSize(28, 22);
            m_alignGroup->addButton(btn, an);
            m_alignButtons[static_cast<size_t>(an - 1)] = btn;
            alignGrid->addWidget(btn, r, c);
        }
    }
    alignWrap->addWidget(alignLbl);
    alignWrap->addSpacing(8);
    alignWrap->addLayout(alignGrid);
    alignWrap->addStretch();
    transformVBox->addLayout(alignWrap);

    m_transformSection->setContentWidget(transformBody);
    root->addWidget(m_transformSection);
}

void EffectControlsPanel::buildMotionFadeSection(QWidget* container, QVBoxLayout* root) {
    // 4. Motion FX, Fade & 3D Tilt Section (Collapsed by default — shows Amber indicator dot when active)
    m_motionFadeSection = new CollapsibleSection(QStringLiteral("Animation, Fade & 3D"), false, container);
    auto* mfBody = new QWidget(m_motionFadeSection);
    auto* mfForm = new QFormLayout(mfBody);
    mfForm->setContentsMargins(8, 6, 8, 8);
    mfForm->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    mfForm->setHorizontalSpacing(8);
    mfForm->setVerticalSpacing(5);

    auto* animRow = new QHBoxLayout();
    animRow->setSpacing(4);
    m_animPresetCombo = new QComboBox(mfBody);
    m_animPresetCombo->addItem(QStringLiteral("Smooth Fade"), static_cast<int>(core::SignAnimationPreset::SmoothFade));
    m_animPresetCombo->addItem(QStringLiteral("Pop-In Bounce"), static_cast<int>(core::SignAnimationPreset::PopIn));
    m_animPresetCombo->addItem(QStringLiteral("Slide Up + Fade"), static_cast<int>(core::SignAnimationPreset::SlideUpFade));
    m_animPresetCombo->addItem(QStringLiteral("Blur Focus Reveal"), static_cast<int>(core::SignAnimationPreset::BlurReveal));
    m_animPresetCombo->addItem(QStringLiteral("Glow Pulse"), static_cast<int>(core::SignAnimationPreset::GlowPulse));
    m_animPresetCombo->addItem(QStringLiteral("Cinematic Zoom"), static_cast<int>(core::SignAnimationPreset::ZoomBreath));
    installWheelScrollGuard(m_animPresetCombo);

    auto* applyAnimBtn = new QPushButton(QStringLiteral("Apply"), mfBody);
    applyAnimBtn->setProperty("compact", true);
    applyAnimBtn->setToolTip(QStringLiteral("Generate real ASS \\t(...) / \\move / \\fad animation tags on selected clip(s)"));
    connect(applyAnimBtn, &QPushButton::clicked, this, &EffectControlsPanel::applySelectedAnimationPreset);

    animRow->addWidget(m_animPresetCombo, 1);
    animRow->addWidget(applyAnimBtn);
    mfForm->addRow(QStringLiteral("FX Preset"), animRow);

    auto* fadeRow = new QHBoxLayout();
    fadeRow->setSpacing(4);
    auto* fadeInScrub = new ScrubSpinBox(mfBody);
    fadeInScrub->setScrubSensitivity(5.0);
    m_fadeInSpin = fadeInScrub;
    m_fadeInSpin->setRange(0, 10000);
    m_fadeInSpin->setSingleStep(50);
    m_fadeInSpin->setPrefix(QStringLiteral("In "));
    m_fadeInSpin->setSuffix(QStringLiteral(" ms"));

    auto* fadeOutScrub = new ScrubSpinBox(mfBody);
    fadeOutScrub->setScrubSensitivity(5.0);
    m_fadeOutSpin = fadeOutScrub;
    m_fadeOutSpin->setRange(0, 10000);
    m_fadeOutSpin->setSingleStep(50);
    m_fadeOutSpin->setPrefix(QStringLiteral("Out "));
    m_fadeOutSpin->setSuffix(QStringLiteral(" ms"));
    fadeRow->addWidget(m_fadeInSpin);
    fadeRow->addWidget(m_fadeOutSpin);
    mfForm->addRow(QStringLiteral("Fade"), fadeRow);

    auto* tiltRow = new QHBoxLayout();
    tiltRow->setSpacing(4);
    auto* rotXScrub = new ScrubDoubleSpinBox(mfBody);
    rotXScrub->setScrubSensitivity(0.5);
    m_rotX = rotXScrub;
    m_rotX->setRange(-180.0, 180.0);
    m_rotX->setDecimals(1);
    m_rotX->setPrefix(QStringLiteral("X "));
    m_rotX->setSuffix(QStringLiteral("°"));
    m_rotX->setToolTip(QStringLiteral("3D Perspective Tilt X (\\frx)"));

    auto* rotYScrub = new ScrubDoubleSpinBox(mfBody);
    rotYScrub->setScrubSensitivity(0.5);
    m_rotY = rotYScrub;
    m_rotY->setRange(-180.0, 180.0);
    m_rotY->setDecimals(1);
    m_rotY->setPrefix(QStringLiteral("Y "));
    m_rotY->setSuffix(QStringLiteral("°"));
    m_rotY->setToolTip(QStringLiteral("3D Perspective Tilt Y (\\fry)"));
    tiltRow->addWidget(m_rotX);
    tiltRow->addWidget(m_rotY);
    mfForm->addRow(QStringLiteral("3D Tilt"), tiltRow);

    m_motionFadeSection->setContentWidget(mfBody);
    root->addWidget(m_motionFadeSection);
}

void EffectControlsPanel::buildKeyframesSection(QWidget* container, QVBoxLayout* root) {
    // 5. Keyframes & Interpolation Curves Section (compiles cleanly into ASS \t(...) & \move)
    m_keyframesSection = new CollapsibleSection(QStringLiteral("Keyframes & Interpolation"), false, container);
    auto* kfBody = new QWidget(m_keyframesSection);
    auto* kfVBox = new QVBoxLayout(kfBody);
    kfVBox->setContentsMargins(8, 6, 8, 8);
    kfVBox->setSpacing(6);

    auto* propRow = new QHBoxLayout();
    propRow->setSpacing(3);
    m_kfPropCombo = new QComboBox(kfBody);
    m_kfPropCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_kfPropCombo->setMinimumContentsLength(7);
    m_kfPropCombo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    const core::KeyframeProperty props[] = {
        core::KeyframeProperty::ScaleUniform,
        core::KeyframeProperty::ScaleX,
        core::KeyframeProperty::ScaleY,
        core::KeyframeProperty::RotationZ,
        core::KeyframeProperty::RotationX,
        core::KeyframeProperty::RotationY,
        core::KeyframeProperty::Opacity,
        core::KeyframeProperty::FontSize,
        core::KeyframeProperty::Border,
        core::KeyframeProperty::Shadow,
        core::KeyframeProperty::Blur,
        core::KeyframeProperty::PosX,
        core::KeyframeProperty::PosY
    };
    for (const auto pr : props) {
        const auto name = core::keyframePropertyDisplayName(pr);
        m_kfPropCombo->addItem(QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())), static_cast<int>(pr));
    }
    installWheelScrollGuard(m_kfPropCombo);

    auto* addKfBtn = new QPushButton(QStringLiteral("+ KF"), kfBody);
    addKfBtn->setProperty("compact", true);
    addKfBtn->setFixedWidth(38);
    addKfBtn->setToolTip(QStringLiteral("Add keyframe at current playhead position"));
    auto* delKfBtn = new QPushButton(QStringLiteral("Del"), kfBody);
    delKfBtn->setProperty("compact", true);
    delKfBtn->setFixedWidth(32);
    delKfBtn->setToolTip(QStringLiteral("Delete selected keyframe"));
    auto* clearKfBtn = new QPushButton(QStringLiteral("Clear"), kfBody);
    clearKfBtn->setProperty("compact", true);
    clearKfBtn->setFixedWidth(40);
    clearKfBtn->setToolTip(QStringLiteral("Clear keyframes on the selected property track"));

    propRow->addWidget(m_kfPropCombo, 1);
    propRow->addWidget(addKfBtn);
    propRow->addWidget(delKfBtn);
    propRow->addWidget(clearKfBtn);
    kfVBox->addLayout(propRow);

    m_kfStrip = new KeyframeTrackStrip(kfBody);
    kfVBox->addWidget(m_kfStrip);

    // Subtle non-intrusive ASS \move compatibility diagnostic strip (visible only when Position path exceeds single \move)
    m_kfCompatBar = new QWidget(kfBody);
    auto* compatLayout = new QHBoxLayout(m_kfCompatBar);
    compatLayout->setContentsMargins(2, 1, 2, 1);
    compatLayout->setSpacing(4);
    m_kfCompatLabel = new QLabel(m_kfCompatBar);
    m_kfCompatLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_kfCompatLabel->setWordWrap(true);
    m_kfCompatLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_kfCompatLabel->setStyleSheet(QStringLiteral("QLabel { color: #e8b85a; font-size: 10.5px; }"));
    m_kfBakeBtn = new QPushButton(QStringLiteral("Bake Path"), m_kfCompatBar);
    m_kfBakeBtn->setProperty("compact", true);
    m_kfBakeBtn->setToolTip(QStringLiteral("Bake multi-segment or eased Position keyframes into exact piecewise ASS events (undoable)"));
    connect(m_kfBakeBtn, &QPushButton::clicked, this, &EffectControlsPanel::bakePositionKeyframesToEvents);
    compatLayout->addWidget(m_kfCompatLabel, 1);
    compatLayout->addWidget(m_kfBakeBtn);
    m_kfCompatBar->setVisible(false);
    kfVBox->addWidget(m_kfCompatBar);

    auto* valRow = new QHBoxLayout();
    valRow->setSpacing(4);
    m_kfTimeSpin = new ScrubSpinBox(kfBody);
    m_kfTimeSpin->setRange(0, 600000);
    m_kfTimeSpin->setSingleStep(50);
    m_kfTimeSpin->setPrefix(QStringLiteral("t "));
    m_kfTimeSpin->setSuffix(QStringLiteral(" ms"));
    m_kfTimeSpin->setToolTip(QStringLiteral("Keyframe timestamp relative to clip start (Enter to apply)"));

    m_kfValueSpin = new ScrubDoubleSpinBox(kfBody);
    m_kfValueSpin->setRange(-4096.0, 8192.0);
    m_kfValueSpin->setDecimals(1);
    m_kfValueSpin->setPrefix(QStringLiteral("val "));
    m_kfValueSpin->setToolTip(QStringLiteral("Keyframe value (drag to scrub, click & press Enter to type)"));

    valRow->addWidget(m_kfTimeSpin, 1);
    valRow->addWidget(m_kfValueSpin, 1);
    kfVBox->addLayout(valRow);

    auto* easeRow = new QHBoxLayout();
    easeRow->setSpacing(4);
    m_kfEasingCombo = new QComboBox(kfBody);
    const core::KeyframeEasing easings[] = {
        core::KeyframeEasing::Linear,
        core::KeyframeEasing::EaseIn,
        core::KeyframeEasing::EaseOut,
        core::KeyframeEasing::EaseInOut,
        core::KeyframeEasing::Hold,
        core::KeyframeEasing::Overshoot,
        core::KeyframeEasing::CustomAccel
    };
    for (const auto ea : easings) {
        const auto name = core::keyframeEasingDisplayName(ea);
        m_kfEasingCombo->addItem(QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())), static_cast<int>(ea));
    }
    installWheelScrollGuard(m_kfEasingCombo);

    m_kfAccelSpin = new ScrubDoubleSpinBox(kfBody);
    m_kfAccelSpin->setRange(0.1, 10.0);
    m_kfAccelSpin->setDecimals(2);
    m_kfAccelSpin->setSingleStep(0.1);
    m_kfAccelSpin->setValue(1.0);
    m_kfAccelSpin->setPrefix(QStringLiteral("acc "));
    m_kfAccelSpin->setFixedWidth(74);
    m_kfAccelSpin->setToolTip(QStringLiteral("Custom ASS \\t acceleration exponent (<1 Ease Out, >1 Ease In)"));

    easeRow->addWidget(m_kfEasingCombo, 1);
    easeRow->addWidget(m_kfAccelSpin);
    kfVBox->addLayout(easeRow);

    m_kfCurvePreview = new KeyframeCurvePreview(kfBody);
    kfVBox->addWidget(m_kfCurvePreview);

    connect(m_kfPropCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        m_selectedKfIndex = 0;
        refreshKeyframeUi();
    });
    connect(addKfBtn, &QPushButton::clicked, this, [this]() { addKeyframeAtPlayhead(-1); });
    connect(delKfBtn, &QPushButton::clicked, this, &EffectControlsPanel::removeSelectedKeyframe);
    connect(clearKfBtn, &QPushButton::clicked, this, &EffectControlsPanel::clearSelectedTrackKeyframes);
    connect(m_kfStrip, &KeyframeTrackStrip::keyframeSelected, this, [this](int idx) {
        m_selectedKfIndex = idx;
        refreshKeyframeUi();
    });
    connect(m_kfStrip, &KeyframeTrackStrip::keyframeAddRequested, this, [this](int64_t relMs) {
        addKeyframeAtPlayhead(relMs);
    });
    connect(m_kfStrip, &KeyframeTrackStrip::keyframeMoved, this, [this](int idx, int64_t newMs, bool finalCommit) {
        const auto prop = static_cast<core::KeyframeProperty>(m_kfPropCombo->currentData().toInt());
        if (auto* tr = findTrack(prop); tr && idx >= 0 && static_cast<size_t>(idx) < tr->points.size()) {
            const int64_t clampedMs = std::max<int64_t>(0, newMs);
            tr->points[static_cast<size_t>(idx)].timeMs = clampedMs;
            m_selectedKfIndex = idx;
            if (finalCommit) {
                core::normalizeKeyframeTrack(*tr);
                for (size_t i = 0; i < tr->points.size(); ++i) {
                    if (tr->points[i].timeMs == clampedMs) {
                        m_selectedKfIndex = static_cast<int>(i);
                        break;
                    }
                }
                commitKeyframeTracks(QStringLiteral("Move Keyframe"));
            } else {
                refreshKeyframeUi();
            }
        }
    });
    connect(m_kfTimeSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int) { applySelectedKeyframeEdits(); });
    connect(m_kfValueSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applySelectedKeyframeEdits(); });
    connect(m_kfEasingCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) { applySelectedKeyframeEdits(); });
    connect(m_kfAccelSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double) { applySelectedKeyframeEdits(); });

    m_keyframesSection->setContentWidget(kfBody);
    root->addWidget(m_keyframesSection);
}

} // namespace aegicut::ui
