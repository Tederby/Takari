#include "ui/widgets/NleWidgets.hpp"

#include <QApplication>
#include <QEnterEvent>
#include <QEvent>
#include <QFocusEvent>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QContextMenuEvent>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace aegicut::ui {

namespace {

class WheelScrollGuardFilter : public QObject {
public:
    explicit WheelScrollGuardFilter(QWidget* target)
        : QObject(target), m_target(target) {}

protected:
    bool eventFilter(QObject* /*watched*/, QEvent* event) override {
        if (event->type() == QEvent::Wheel && m_target && !m_target->hasFocus()) {
            event->ignore();
            return true;
        }
        return false;
    }

private:
    QWidget* m_target{nullptr};
};

} // namespace

void installWheelScrollGuard(QWidget* widget) {
    if (!widget) {
        return;
    }
    widget->setFocusPolicy(Qt::StrongFocus);
    widget->installEventFilter(new WheelScrollGuardFilter(widget));
}

QString workspacePresetName(WorkspacePreset preset) {
    switch (preset) {
        case WorkspacePreset::Subtitling:  return QStringLiteral("Subtitling");
        case WorkspacePreset::AudioSync:   return QStringLiteral("Audio & Sync");
        case WorkspacePreset::Typesetting: return QStringLiteral("Typesetting");
        case WorkspacePreset::Lua:         return QStringLiteral("Lua & FX");
        case WorkspacePreset::Review:      return QStringLiteral("Review & Export");
    }
    return QStringLiteral("Subtitling");
}

QString workspacePresetKey(WorkspacePreset preset) {
    switch (preset) {
        case WorkspacePreset::Subtitling:  return QStringLiteral("subtitling");
        case WorkspacePreset::AudioSync:   return QStringLiteral("audio_sync");
        case WorkspacePreset::Typesetting: return QStringLiteral("typesetting");
        case WorkspacePreset::Lua:         return QStringLiteral("lua");
        case WorkspacePreset::Review:      return QStringLiteral("review");
    }
    return QStringLiteral("subtitling");
}

WorkspacePreset workspacePresetFromKey(const QString& key) {
    const QString lower = key.trimmed().toLower();
    if (lower == QLatin1String("audio_sync") || lower == QLatin1String("karaoke")) return WorkspacePreset::AudioSync;
    if (lower == QLatin1String("typesetting")) return WorkspacePreset::Typesetting;
    if (lower == QLatin1String("lua") || lower == QLatin1String("scripting")) return WorkspacePreset::Lua;
    if (lower == QLatin1String("review")) return WorkspacePreset::Review;
    return WorkspacePreset::Subtitling;
}

// ---------------- WorkspaceSwitcherBar ----------------

WorkspaceSwitcherBar::WorkspaceSwitcherBar(QWidget* parent)
    : QWidget(parent) {
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setFixedHeight(26);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    m_tabs = {{
        {WorkspacePreset::Subtitling,  QStringLiteral("Subtitling"),      {}},
        {WorkspacePreset::AudioSync,   QStringLiteral("Audio & Sync"),    {}},
        {WorkspacePreset::Typesetting, QStringLiteral("Typesetting"),     {}},
        {WorkspacePreset::Lua,         QStringLiteral("Lua & FX"),        {}},
        {WorkspacePreset::Review,      QStringLiteral("Review & Export"), {}}
    }};
    recomputeRects();
}

void WorkspaceSwitcherBar::setActiveWorkspace(WorkspacePreset preset) {
    if (m_active == preset) {
        return;
    }
    m_active = preset;
    update();
}

void WorkspaceSwitcherBar::recomputeRects() const {
    QFont f = font();
    f.setPointSizeF(9.0);
    f.setWeight(QFont::DemiBold);
    const QFontMetrics fm(f);

    int x = 2;
    for (auto& tab : m_tabs) {
        const int w = fm.horizontalAdvance(tab.label) + 22;
        tab.rect = QRect(x, 0, w, height());
        x += w + 2;
    }
}

QSize WorkspaceSwitcherBar::sizeHint() const {
    recomputeRects();
    const int right = m_tabs.back().rect.right() + 4;
    return QSize(std::max(280, right), 26);
}

void WorkspaceSwitcherBar::paintEvent(QPaintEvent* /*event*/) {
    recomputeRects();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, false);

    QFont f = font();
    f.setPointSizeF(9.0);

    for (size_t i = 0; i < m_tabs.size(); ++i) {
        const auto& tab = m_tabs[i];
        const bool active = (tab.preset == m_active);
        const bool hovered = (static_cast<int>(i) == m_hoverIdx);

        if (active) {
            p.fillRect(tab.rect.adjusted(0, 1, 0, -1), QColor(34, 37, 46));
            p.fillRect(tab.rect.left() + 2, tab.rect.bottom() - 1, tab.rect.width() - 4, 2, QColor(255, 178, 36));
        } else if (hovered) {
            p.fillRect(tab.rect.adjusted(0, 1, 0, -1), QColor(28, 30, 38));
        }

        f.setWeight(active ? QFont::DemiBold : QFont::Normal);
        p.setFont(f);
        p.setPen(active ? QColor(238, 240, 245) : (hovered ? QColor(200, 204, 216) : QColor(140, 146, 164)));
        p.drawText(tab.rect, Qt::AlignCenter, tab.label);
    }
}

void WorkspaceSwitcherBar::mouseMoveEvent(QMouseEvent* event) {
    recomputeRects();
    const QPoint pos = event->position().toPoint();
    int hit = -1;
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i].rect.contains(pos)) {
            hit = static_cast<int>(i);
            break;
        }
    }
    if (hit != m_hoverIdx) {
        m_hoverIdx = hit;
        update();
    }
}

void WorkspaceSwitcherBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    recomputeRects();
    const QPoint pos = event->position().toPoint();
    for (const auto& tab : m_tabs) {
        if (tab.rect.contains(pos)) {
            if (tab.preset != m_active) {
                m_active = tab.preset;
                update();
            }
            emit workspaceSelected(tab.preset);
            event->accept();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void WorkspaceSwitcherBar::contextMenuEvent(QContextMenuEvent* event) {
    recomputeRects();
    WorkspacePreset target = m_active;
    for (const auto& tab : m_tabs) {
        if (tab.rect.contains(event->pos())) {
            target = tab.preset;
            break;
        }
    }
    QMenu menu(this);
    QAction* switchAct = menu.addAction(QStringLiteral("Switch to %1").arg(workspacePresetName(target)));
    QAction* resetAct = menu.addAction(QStringLiteral("Reset %1 to Saved Layout").arg(workspacePresetName(target)));
    QAction* chosen = menu.exec(event->globalPos());
    if (chosen == switchAct) {
        setActiveWorkspace(target);
        emit workspaceSelected(target);
    } else if (chosen == resetAct) {
        emit workspaceResetRequested(target);
    }
}

void WorkspaceSwitcherBar::leaveEvent(QEvent* /*event*/) {
    if (m_hoverIdx != -1) {
        m_hoverIdx = -1;
        update();
    }
}

// ---------------- ColorSwatchButton ----------------

ColorSwatchButton::ColorSwatchButton(const QString& label, QWidget* parent)
    : QPushButton(parent), m_label(label) {
    setFixedHeight(26);
    setCursor(Qt::PointingHandCursor);
    setProperty("compact", true);
}

void ColorSwatchButton::setLabel(const QString& label) {
    if (m_label == label) {
        return;
    }
    m_label = label;
    updateGeometry();
    update();
}

void ColorSwatchButton::setSwatchColor(const QColor& color, bool mixed) {
    m_color = color;
    m_mixed = mixed;
    update();
}

QSize ColorSwatchButton::sizeHint() const {
    const int textW = fontMetrics().horizontalAdvance(m_label);
    return QSize(std::max(64, textW + 34), 26);
}

QSize ColorSwatchButton::minimumSizeHint() const {
    const int textW = fontMetrics().horizontalAdvance(m_label);
    return QSize(std::max(52, textW + 30), 26);
}

void ColorSwatchButton::paintEvent(QPaintEvent* event) {
    QPushButton::paintEvent(event);

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRect swatchRect(6, 5, 16, height() - 10);
    if (m_mixed) {
        p.setPen(QColor(120, 126, 148));
        p.setBrush(QColor(42, 46, 60));
        p.drawRoundedRect(swatchRect, 2.0, 2.0);
        p.drawLine(swatchRect.bottomLeft(), swatchRect.topRight());
    } else {
        if (m_color.alpha() < 255) {
            constexpr int kCell = 4;
            for (int y = swatchRect.top(); y <= swatchRect.bottom(); y += kCell) {
                for (int x = swatchRect.left(); x <= swatchRect.right(); x += kCell) {
                    const bool alt = (((x - swatchRect.left()) / kCell + (y - swatchRect.top()) / kCell) % 2) == 0;
                    const QRect cell(
                        x, y,
                        std::min(kCell, swatchRect.right() - x + 1),
                        std::min(kCell, swatchRect.bottom() - y + 1)
                    );
                    p.fillRect(cell, alt ? QColor(58, 62, 74) : QColor(34, 37, 46));
                }
            }
        }
        p.setPen(QColor(72, 78, 102));
        p.setBrush(m_color);
        p.drawRoundedRect(swatchRect, 2.0, 2.0);
    }

    p.setPen(isEnabled() ? QColor(224, 227, 238) : QColor(98, 104, 126));
    p.drawText(rect().adjusted(28, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft, m_label);
}

// ---------------- Shared Scrub SpinBox Logic (Non-QObject Helper) ----------------

namespace detail {

template <typename SpinT, typename ValueT>
struct ScrubSpinOps {
    static void init(SpinT* spin) {
        spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
        spin->setKeyboardTracking(false); // Direct typing commits on Enter or focus loss, never mid-keystroke!
        spin->setLocale(QLocale::c());
        spin->setProperty("nleScrub", true);
        spin->setFocusPolicy(Qt::ClickFocus);
        if (QLineEdit* le = spin->lineEdit()) {
            le->setReadOnly(true);
            le->setFocusPolicy(Qt::ClickFocus);
            le->installEventFilter(spin);
            le->setCursor(Qt::SizeHorCursor);
        }
    }

    static void enterTextEditMode(SpinT* spin) {
        auto& st = spin->m_scrub;
        if (st.textEditMode) {
            return;
        }
        st.preEditValue = spin->value();
        st.preEditSpecialText = spin->specialValueText();
        st.textEditMode = true;
        if (!st.preEditSpecialText.isEmpty()) {
            const QSignalBlocker b(spin);
            spin->setSpecialValueText(QString());
            if (QLineEdit* le = spin->lineEdit()) {
                le->clear();
            }
        }
        if (QLineEdit* le = spin->lineEdit()) {
            le->setReadOnly(false);
            le->setCursor(Qt::IBeamCursor);
            le->setFocus(Qt::MouseFocusReason);
            le->selectAll();
        }
    }

    static void commitTextEditMode(SpinT* spin) {
        auto& st = spin->m_scrub;
        if (!st.textEditMode) {
            return;
        }
        st.textEditMode = false;
        const QString raw = spin->lineEdit() ? spin->lineEdit()->text().trimmed() : QString();
        if (raw.isEmpty()) {
            const QSignalBlocker b(spin);
            spin->setSpecialValueText(st.preEditSpecialText);
            spin->setValue(st.preEditValue);
        } else {
            spin->interpretText();
        }
        if (QLineEdit* le = spin->lineEdit()) {
            le->deselect();
            le->setReadOnly(true);
            le->setCursor(Qt::SizeHorCursor);
        }
    }

    static void cancelTextEditMode(SpinT* spin) {
        auto& st = spin->m_scrub;
        if (!st.textEditMode) {
            return;
        }
        st.textEditMode = false;
        {
            const QSignalBlocker b(spin);
            spin->setSpecialValueText(st.preEditSpecialText);
            spin->setValue(st.preEditValue);
        }
        if (QLineEdit* le = spin->lineEdit()) {
            le->deselect();
            le->setReadOnly(true);
            le->setCursor(Qt::SizeHorCursor);
        }
    }

    static void handleEnter(SpinT* spin) {
        if (QLineEdit* le = spin->lineEdit(); le && !spin->m_scrub.textEditMode) {
            le->setCursor(Qt::SizeHorCursor);
        }
    }

    static void handleFocusOut(SpinT* spin) {
        auto& st = spin->m_scrub;
        if (st.pressed) {
            st.pressed = false;
            st.scrubbing = false;
            spin->releaseMouse();
        }
        // Commit typed text cleanly on focus loss (e.g. Tab or clicking another control); Escape still cancels.
        commitTextEditMode(spin);
    }

    static bool handleKeyPress(SpinT* spin, QKeyEvent* event) {
        if (spin->m_scrub.textEditMode && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
            commitTextEditMode(spin);
            spin->clearFocus();
            event->accept();
            return true;
        }
        if (spin->m_scrub.textEditMode && event->key() == Qt::Key_Escape) {
            cancelTextEditMode(spin);
            spin->clearFocus();
            event->accept();
            return true;
        }
        return false;
    }

    static bool handleWheel(SpinT* spin, QWheelEvent* event) {
        if (!spin->m_scrub.textEditMode) {
            event->ignore();
            return true;
        }
        return false;
    }

    static bool handleMousePress(SpinT* spin, QMouseEvent* event) {
        auto& st = spin->m_scrub;
        if (!st.textEditMode && event->button() == Qt::LeftButton) {
            st.pressed = true;
            st.scrubbing = false;
            st.pressGlobalPos = event->globalPosition().toPoint();
            st.lastGlobalX = st.pressGlobalPos.x();
            st.accumValue = static_cast<double>(spin->value());
            spin->grabMouse(Qt::SizeHorCursor);
            event->accept();
            return true;
        }
        return false;
    }

    static bool handleMouseMove(SpinT* spin, QMouseEvent* event) {
        auto& st = spin->m_scrub;
        if (st.pressed && !st.textEditMode) {
            const QPoint gp = event->globalPosition().toPoint();
            const int totalDx = gp.x() - st.pressGlobalPos.x();
            const int stepDx = gp.x() - st.lastGlobalX;
            st.lastGlobalX = gp.x();
            if (!st.scrubbing && std::abs(totalDx) >= 3) {
                st.scrubbing = true;
                if (!spin->specialValueText().isEmpty()) {
                    spin->setSpecialValueText(QString());
                    const ValueT fallback = st.mixedScrubBase.has_value()
                                                ? std::clamp(*st.mixedScrubBase, spin->minimum(), spin->maximum())
                                                : std::clamp(ValueT{0}, spin->minimum(), spin->maximum());
                    st.accumValue = static_cast<double>(fallback);
                }
            }
            if (st.scrubbing && stepDx != 0) {
                double scale = st.sensitivity;
                if ((event->modifiers() & Qt::ShiftModifier) != 0) scale *= st.shiftScale;
                if ((event->modifiers() & Qt::ControlModifier) != 0) scale *= 5.0;
                st.accumValue = std::clamp(
                    st.accumValue + static_cast<double>(stepDx) * scale,
                    static_cast<double>(spin->minimum()),
                    static_cast<double>(spin->maximum())
                );
                if constexpr (std::is_integral_v<ValueT>) {
                    spin->setValue(static_cast<ValueT>(std::lround(st.accumValue)));
                } else {
                    spin->setValue(st.accumValue);
                }
            }
            event->accept();
            return true;
        }
        return false;
    }

    static bool handleMouseRelease(SpinT* spin, QMouseEvent* event) {
        auto& st = spin->m_scrub;
        if (st.pressed && event->button() == Qt::LeftButton) {
            const bool wasScrub = st.scrubbing;
            st.pressed = false;
            st.scrubbing = false;
            spin->releaseMouse();
            if (!wasScrub) {
                enterTextEditMode(spin);
            } else {
                emit spin->editingFinished();
            }
            event->accept();
            return true;
        }
        return false;
    }

    static bool handleEventFilter(SpinT* spin, QObject* watched, QEvent* event) {
        if (watched == spin->lineEdit()) {
            auto& st = spin->m_scrub;
            if (event->type() == QEvent::Wheel && !st.textEditMode) {
                event->ignore();
                return true;
            }
            if (!st.textEditMode) {
                if (event->type() == QEvent::MouseButtonPress) {
                    auto* me = static_cast<QMouseEvent*>(event);
                    if (me->button() == Qt::LeftButton) {
                        handleMousePress(spin, me);
                        return true;
                    }
                } else if (event->type() == QEvent::MouseMove && st.pressed) {
                    handleMouseMove(spin, static_cast<QMouseEvent*>(event));
                    return true;
                } else if (event->type() == QEvent::MouseButtonRelease && st.pressed) {
                    handleMouseRelease(spin, static_cast<QMouseEvent*>(event));
                    return true;
                } else if (event->type() == QEvent::MouseButtonDblClick) {
                    enterTextEditMode(spin);
                    return true;
                }
            } else if (event->type() == QEvent::FocusOut) {
                commitTextEditMode(spin);
            }
        }
        return false;
    }
};

} // namespace detail

// ---------------- ScrubDoubleSpinBox ----------------

ScrubDoubleSpinBox::ScrubDoubleSpinBox(QWidget* parent)
    : QDoubleSpinBox(parent) {
    detail::ScrubSpinOps<ScrubDoubleSpinBox, double>::init(this);
}

void ScrubDoubleSpinBox::enterEvent(QEnterEvent* event) {
    detail::ScrubSpinOps<ScrubDoubleSpinBox, double>::handleEnter(this);
    QDoubleSpinBox::enterEvent(event);
}

void ScrubDoubleSpinBox::focusOutEvent(QFocusEvent* event) {
    detail::ScrubSpinOps<ScrubDoubleSpinBox, double>::handleFocusOut(this);
    QDoubleSpinBox::focusOutEvent(event);
}

void ScrubDoubleSpinBox::keyPressEvent(QKeyEvent* event) {
    if (!detail::ScrubSpinOps<ScrubDoubleSpinBox, double>::handleKeyPress(this, event)) {
        QDoubleSpinBox::keyPressEvent(event);
    }
}

void ScrubDoubleSpinBox::wheelEvent(QWheelEvent* event) {
    if (!detail::ScrubSpinOps<ScrubDoubleSpinBox, double>::handleWheel(this, event)) {
        QDoubleSpinBox::wheelEvent(event);
    }
}

void ScrubDoubleSpinBox::mousePressEvent(QMouseEvent* event) {
    if (!detail::ScrubSpinOps<ScrubDoubleSpinBox, double>::handleMousePress(this, event)) {
        QDoubleSpinBox::mousePressEvent(event);
    }
}

void ScrubDoubleSpinBox::mouseMoveEvent(QMouseEvent* event) {
    if (!detail::ScrubSpinOps<ScrubDoubleSpinBox, double>::handleMouseMove(this, event)) {
        QDoubleSpinBox::mouseMoveEvent(event);
    }
}

void ScrubDoubleSpinBox::mouseReleaseEvent(QMouseEvent* event) {
    if (!detail::ScrubSpinOps<ScrubDoubleSpinBox, double>::handleMouseRelease(this, event)) {
        QDoubleSpinBox::mouseReleaseEvent(event);
    }
}

bool ScrubDoubleSpinBox::eventFilter(QObject* watched, QEvent* event) {
    if (detail::ScrubSpinOps<ScrubDoubleSpinBox, double>::handleEventFilter(this, watched, event)) {
        return true;
    }
    return QDoubleSpinBox::eventFilter(watched, event);
}

// ---------------- ScrubSpinBox ----------------

ScrubSpinBox::ScrubSpinBox(QWidget* parent)
    : QSpinBox(parent) {
    detail::ScrubSpinOps<ScrubSpinBox, int>::init(this);
}

void ScrubSpinBox::enterEvent(QEnterEvent* event) {
    detail::ScrubSpinOps<ScrubSpinBox, int>::handleEnter(this);
    QSpinBox::enterEvent(event);
}

void ScrubSpinBox::focusOutEvent(QFocusEvent* event) {
    detail::ScrubSpinOps<ScrubSpinBox, int>::handleFocusOut(this);
    QSpinBox::focusOutEvent(event);
}

void ScrubSpinBox::keyPressEvent(QKeyEvent* event) {
    if (!detail::ScrubSpinOps<ScrubSpinBox, int>::handleKeyPress(this, event)) {
        QSpinBox::keyPressEvent(event);
    }
}

void ScrubSpinBox::wheelEvent(QWheelEvent* event) {
    if (!detail::ScrubSpinOps<ScrubSpinBox, int>::handleWheel(this, event)) {
        QSpinBox::wheelEvent(event);
    }
}

void ScrubSpinBox::mousePressEvent(QMouseEvent* event) {
    if (!detail::ScrubSpinOps<ScrubSpinBox, int>::handleMousePress(this, event)) {
        QSpinBox::mousePressEvent(event);
    }
}

void ScrubSpinBox::mouseMoveEvent(QMouseEvent* event) {
    if (!detail::ScrubSpinOps<ScrubSpinBox, int>::handleMouseMove(this, event)) {
        QSpinBox::mouseMoveEvent(event);
    }
}

void ScrubSpinBox::mouseReleaseEvent(QMouseEvent* event) {
    if (!detail::ScrubSpinOps<ScrubSpinBox, int>::handleMouseRelease(this, event)) {
        QSpinBox::mouseReleaseEvent(event);
    }
}

bool ScrubSpinBox::eventFilter(QObject* watched, QEvent* event) {
    if (detail::ScrubSpinOps<ScrubSpinBox, int>::handleEventFilter(this, watched, event)) {
        return true;
    }
    return QSpinBox::eventFilter(watched, event);
}

// ---------------- CollapsibleSection ----------------

class CollapsibleSection::HeaderWidget : public QWidget {
public:
    HeaderWidget(const QString& title, CollapsibleSection* owner)
        : QWidget(owner), m_title(title), m_owner(owner) {
        setFixedHeight(24);
        setMouseTracking(true);
        setCursor(Qt::PointingHandCursor);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        // Flat NLE bar (zero bubbly card border)
        p.fillRect(rect(), m_hovered ? QColor(34, 36, 44) : QColor(27, 29, 36));
        p.setPen(QColor(42, 45, 56));
        p.drawLine(0, 0, width(), 0);

        // Disclosure triangle chevron
        const bool expanded = m_owner->isExpanded();
        p.setPen(Qt::NoPen);
        p.setBrush(expanded ? QColor(178, 184, 200) : QColor(128, 134, 150));
        QPolygonF tri;
        if (expanded) {
            tri << QPointF(8.0, 9.5) << QPointF(15.0, 9.5) << QPointF(11.5, 14.5);
        } else {
            tri << QPointF(9.5, 8.0) << QPointF(14.5, 11.5) << QPointF(9.5, 15.0);
        }
        p.drawPolygon(tri);

        // Crisp uppercase NLE section label
        QFont f = font();
        f.setPointSizeF(8.5);
        f.setWeight(QFont::DemiBold);
        f.setLetterSpacing(QFont::AbsoluteSpacing, 0.5);
        p.setFont(f);
        p.setPen(expanded ? QColor(206, 210, 222) : QColor(148, 154, 170));
        p.drawText(rect().adjusted(22, 0, -18, 0), Qt::AlignVCenter | Qt::AlignLeft, m_title.toUpper());

        // Subtle Amber active-override dot when overrides exist in this section
        if (m_owner->hasActiveIndicator()) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(255, 178, 36));
            p.drawEllipse(QPointF(width() - 10.0, height() * 0.5), 2.6, 2.6);
        }
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) {
            m_owner->setExpanded(!m_owner->isExpanded());
            event->accept();
            return;
        }
        QWidget::mousePressEvent(event);
    }

    void enterEvent(QEnterEvent* /*event*/) override {
        m_hovered = true;
        update();
    }

    void leaveEvent(QEvent* /*event*/) override {
        m_hovered = false;
        update();
    }

private:
    QString m_title;
    CollapsibleSection* m_owner{nullptr};
    bool m_hovered{false};
};

CollapsibleSection::CollapsibleSection(const QString& title, bool expanded, QWidget* parent)
    : QWidget(parent), m_expanded(expanded) {
    m_rootLayout = new QVBoxLayout(this);
    m_rootLayout->setContentsMargins(0, 0, 0, 0);
    m_rootLayout->setSpacing(0);

    m_header = new HeaderWidget(title, this);
    m_rootLayout->addWidget(m_header);
}

void CollapsibleSection::setContentWidget(QWidget* content) {
    if (m_content) {
        m_rootLayout->removeWidget(m_content);
        m_content->deleteLater();
    }
    m_content = content;
    if (m_content) {
        m_content->setParent(this);
        m_rootLayout->addWidget(m_content);
        m_content->setVisible(m_expanded);
    }
}

void CollapsibleSection::setExpanded(bool expanded) {
    if (m_expanded == expanded) {
        return;
    }
    m_expanded = expanded;
    if (m_content) {
        m_content->setVisible(m_expanded);
    }
    if (m_header) {
        m_header->update();
    }
    emit toggled(m_expanded);
}

void CollapsibleSection::setActiveIndicator(bool active) {
    if (m_activeIndicator == active) {
        return;
    }
    m_activeIndicator = active;
    if (m_header) {
        m_header->update();
    }
}

} // namespace aegicut::ui
