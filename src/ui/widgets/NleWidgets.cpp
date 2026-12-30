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

// ---------------- ScrubDoubleSpinBox ----------------

ScrubDoubleSpinBox::ScrubDoubleSpinBox(QWidget* parent)
    : QDoubleSpinBox(parent) {
    setButtonSymbols(QAbstractSpinBox::NoButtons);
    setKeyboardTracking(false); // Direct typing commits on Enter or focus loss, never mid-keystroke!
    setLocale(QLocale::c());
    setProperty("nleScrub", true);
    setFocusPolicy(Qt::ClickFocus);
    if (QLineEdit* le = lineEdit()) {
        le->setReadOnly(true);
        le->setFocusPolicy(Qt::ClickFocus);
        le->installEventFilter(this);
        le->setCursor(Qt::SizeHorCursor);
    }
}

void ScrubDoubleSpinBox::enterTextEditMode() {
    if (m_textEditMode) {
        return;
    }
    m_preEditValue = value();
    m_preEditSpecialText = specialValueText();
    m_textEditMode = true;
    if (!m_preEditSpecialText.isEmpty()) {
        const QSignalBlocker b(this);
        setSpecialValueText(QString());
        if (QLineEdit* le = lineEdit()) {
            le->clear();
        }
    }
    if (QLineEdit* le = lineEdit()) {
        le->setReadOnly(false);
        le->setCursor(Qt::IBeamCursor);
        le->setFocus(Qt::MouseFocusReason);
        le->selectAll();
    }
}

void ScrubDoubleSpinBox::commitTextEditMode() {
    if (!m_textEditMode) {
        return;
    }
    m_textEditMode = false;
    const QString raw = lineEdit() ? lineEdit()->text().trimmed() : QString();
    if (raw.isEmpty()) {
        const QSignalBlocker b(this);
        setSpecialValueText(m_preEditSpecialText);
        setValue(m_preEditValue);
    } else {
        interpretText();
    }
    if (QLineEdit* le = lineEdit()) {
        le->deselect();
        le->setReadOnly(true);
        le->setCursor(Qt::SizeHorCursor);
    }
}

void ScrubDoubleSpinBox::cancelTextEditMode() {
    if (!m_textEditMode) {
        return;
    }
    m_textEditMode = false;
    {
        const QSignalBlocker b(this);
        setSpecialValueText(m_preEditSpecialText);
        setValue(m_preEditValue);
    }
    if (QLineEdit* le = lineEdit()) {
        le->deselect();
        le->setReadOnly(true);
        le->setCursor(Qt::SizeHorCursor);
    }
}

void ScrubDoubleSpinBox::enterEvent(QEnterEvent* event) {
    if (QLineEdit* le = lineEdit(); le && !m_textEditMode) {
        le->setCursor(Qt::SizeHorCursor);
    }
    QDoubleSpinBox::enterEvent(event);
}

void ScrubDoubleSpinBox::focusOutEvent(QFocusEvent* event) {
    if (m_pressed) {
        m_pressed = false;
        m_scrubbing = false;
        releaseMouse();
    }
    // Commit typed text cleanly on focus loss (e.g. Tab or clicking another control); Escape still cancels.
    commitTextEditMode();
    QDoubleSpinBox::focusOutEvent(event);
}

void ScrubDoubleSpinBox::keyPressEvent(QKeyEvent* event) {
    if (m_textEditMode && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        commitTextEditMode();
        clearFocus();
        event->accept();
        return;
    }
    if (m_textEditMode && event->key() == Qt::Key_Escape) {
        cancelTextEditMode();
        clearFocus();
        event->accept();
        return;
    }
    QDoubleSpinBox::keyPressEvent(event);
}

void ScrubDoubleSpinBox::wheelEvent(QWheelEvent* event) {
    if (!m_textEditMode) {
        event->ignore();
        return;
    }
    QDoubleSpinBox::wheelEvent(event);
}

void ScrubDoubleSpinBox::mousePressEvent(QMouseEvent* event) {
    if (!m_textEditMode && event->button() == Qt::LeftButton) {
        m_pressed = true;
        m_scrubbing = false;
        m_pressGlobalPos = event->globalPosition().toPoint();
        m_lastGlobalX = m_pressGlobalPos.x();
        m_accumValue = value();
        grabMouse(Qt::SizeHorCursor);
        event->accept();
        return;
    }
    QDoubleSpinBox::mousePressEvent(event);
}

void ScrubDoubleSpinBox::mouseMoveEvent(QMouseEvent* event) {
    if (m_pressed && !m_textEditMode) {
        const QPoint gp = event->globalPosition().toPoint();
        const int totalDx = gp.x() - m_pressGlobalPos.x();
        const int stepDx = gp.x() - m_lastGlobalX;
        m_lastGlobalX = gp.x();
        if (!m_scrubbing && std::abs(totalDx) >= 3) {
            m_scrubbing = true;
            if (!specialValueText().isEmpty()) {
                setSpecialValueText(QString());
                m_accumValue = m_mixedScrubBase.has_value()
                                   ? std::clamp(*m_mixedScrubBase, minimum(), maximum())
                                   : std::clamp(0.0, minimum(), maximum());
            }
        }
        if (m_scrubbing && stepDx != 0) {
            double scale = m_sensitivity;
            if ((event->modifiers() & Qt::ShiftModifier) != 0) scale *= 0.1;
            if ((event->modifiers() & Qt::ControlModifier) != 0) scale *= 5.0;
            m_accumValue = std::clamp(m_accumValue + static_cast<double>(stepDx) * scale, minimum(), maximum());
            setValue(m_accumValue);
        }
        event->accept();
        return;
    }
    QDoubleSpinBox::mouseMoveEvent(event);
}

void ScrubDoubleSpinBox::mouseReleaseEvent(QMouseEvent* event) {
    if (m_pressed && event->button() == Qt::LeftButton) {
        const bool wasScrub = m_scrubbing;
        m_pressed = false;
        m_scrubbing = false;
        releaseMouse();
        if (!wasScrub) {
            enterTextEditMode();
        } else {
            emit editingFinished();
        }
        event->accept();
        return;
    }
    QDoubleSpinBox::mouseReleaseEvent(event);
}

bool ScrubDoubleSpinBox::eventFilter(QObject* watched, QEvent* event) {
    if (watched == lineEdit()) {
        if (event->type() == QEvent::Wheel && !m_textEditMode) {
            event->ignore();
            return true;
        }
        if (!m_textEditMode) {
            if (event->type() == QEvent::MouseButtonPress) {
                auto* me = static_cast<QMouseEvent*>(event);
                if (me->button() == Qt::LeftButton) {
                    mousePressEvent(me);
                    return true;
                }
            } else if (event->type() == QEvent::MouseMove && m_pressed) {
                mouseMoveEvent(static_cast<QMouseEvent*>(event));
                return true;
            } else if (event->type() == QEvent::MouseButtonRelease && m_pressed) {
                mouseReleaseEvent(static_cast<QMouseEvent*>(event));
                return true;
            } else if (event->type() == QEvent::MouseButtonDblClick) {
                enterTextEditMode();
                return true;
            }
        } else if (event->type() == QEvent::FocusOut) {
            commitTextEditMode();
        }
    }
    return QDoubleSpinBox::eventFilter(watched, event);
}

// ---------------- ScrubSpinBox ----------------

ScrubSpinBox::ScrubSpinBox(QWidget* parent)
    : QSpinBox(parent) {
    setButtonSymbols(QAbstractSpinBox::NoButtons);
    setKeyboardTracking(false); // Direct typing commits on Enter or focus loss, never mid-keystroke!
    setLocale(QLocale::c());
    setProperty("nleScrub", true);
    setFocusPolicy(Qt::ClickFocus);
    if (QLineEdit* le = lineEdit()) {
        le->setReadOnly(true);
        le->setFocusPolicy(Qt::ClickFocus);
        le->installEventFilter(this);
        le->setCursor(Qt::SizeHorCursor);
    }
}

void ScrubSpinBox::enterTextEditMode() {
    if (m_textEditMode) {
        return;
    }
    m_preEditValue = value();
    m_preEditSpecialText = specialValueText();
    m_textEditMode = true;
    if (!m_preEditSpecialText.isEmpty()) {
        const QSignalBlocker b(this);
        setSpecialValueText(QString());
        if (QLineEdit* le = lineEdit()) {
            le->clear();
        }
    }
    if (QLineEdit* le = lineEdit()) {
        le->setReadOnly(false);
        le->setCursor(Qt::IBeamCursor);
        le->setFocus(Qt::MouseFocusReason);
        le->selectAll();
    }
}

void ScrubSpinBox::commitTextEditMode() {
    if (!m_textEditMode) {
        return;
    }
    m_textEditMode = false;
    const QString raw = lineEdit() ? lineEdit()->text().trimmed() : QString();
    if (raw.isEmpty()) {
        const QSignalBlocker b(this);
        setSpecialValueText(m_preEditSpecialText);
        setValue(m_preEditValue);
    } else {
        interpretText();
    }
    if (QLineEdit* le = lineEdit()) {
        le->deselect();
        le->setReadOnly(true);
        le->setCursor(Qt::SizeHorCursor);
    }
}

void ScrubSpinBox::cancelTextEditMode() {
    if (!m_textEditMode) {
        return;
    }
    m_textEditMode = false;
    {
        const QSignalBlocker b(this);
        setSpecialValueText(m_preEditSpecialText);
        setValue(m_preEditValue);
    }
    if (QLineEdit* le = lineEdit()) {
        le->deselect();
        le->setReadOnly(true);
        le->setCursor(Qt::SizeHorCursor);
    }
}

void ScrubSpinBox::enterEvent(QEnterEvent* event) {
    if (QLineEdit* le = lineEdit(); le && !m_textEditMode) {
        le->setCursor(Qt::SizeHorCursor);
    }
    QSpinBox::enterEvent(event);
}

void ScrubSpinBox::focusOutEvent(QFocusEvent* event) {
    if (m_pressed) {
        m_pressed = false;
        m_scrubbing = false;
        releaseMouse();
    }
    commitTextEditMode();
    QSpinBox::focusOutEvent(event);
}

void ScrubSpinBox::keyPressEvent(QKeyEvent* event) {
    if (m_textEditMode && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)) {
        commitTextEditMode();
        clearFocus();
        event->accept();
        return;
    }
    if (m_textEditMode && event->key() == Qt::Key_Escape) {
        cancelTextEditMode();
        clearFocus();
        event->accept();
        return;
    }
    QSpinBox::keyPressEvent(event);
}

void ScrubSpinBox::wheelEvent(QWheelEvent* event) {
    if (!m_textEditMode) {
        event->ignore();
        return;
    }
    QSpinBox::wheelEvent(event);
}

void ScrubSpinBox::mousePressEvent(QMouseEvent* event) {
    if (!m_textEditMode && event->button() == Qt::LeftButton) {
        m_pressed = true;
        m_scrubbing = false;
        m_pressGlobalPos = event->globalPosition().toPoint();
        m_lastGlobalX = m_pressGlobalPos.x();
        m_accumValue = static_cast<double>(value());
        grabMouse(Qt::SizeHorCursor);
        event->accept();
        return;
    }
    QSpinBox::mousePressEvent(event);
}

void ScrubSpinBox::mouseMoveEvent(QMouseEvent* event) {
    if (m_pressed && !m_textEditMode) {
        const QPoint gp = event->globalPosition().toPoint();
        const int totalDx = gp.x() - m_pressGlobalPos.x();
        const int stepDx = gp.x() - m_lastGlobalX;
        m_lastGlobalX = gp.x();
        if (!m_scrubbing && std::abs(totalDx) >= 3) {
            m_scrubbing = true;
            if (!specialValueText().isEmpty()) {
                setSpecialValueText(QString());
                m_accumValue = static_cast<double>(
                    m_mixedScrubBase.has_value()
                        ? std::clamp(*m_mixedScrubBase, minimum(), maximum())
                        : std::clamp(0, minimum(), maximum())
                );
            }
        }
        if (m_scrubbing && stepDx != 0) {
            double scale = m_sensitivity;
            if ((event->modifiers() & Qt::ShiftModifier) != 0) scale *= 0.25;
            if ((event->modifiers() & Qt::ControlModifier) != 0) scale *= 5.0;
            m_accumValue = std::clamp(
                m_accumValue + static_cast<double>(stepDx) * scale,
                static_cast<double>(minimum()),
                static_cast<double>(maximum())
            );
            setValue(static_cast<int>(std::lround(m_accumValue)));
        }
        event->accept();
        return;
    }
    QSpinBox::mouseMoveEvent(event);
}

void ScrubSpinBox::mouseReleaseEvent(QMouseEvent* event) {
    if (m_pressed && event->button() == Qt::LeftButton) {
        const bool wasScrub = m_scrubbing;
        m_pressed = false;
        m_scrubbing = false;
        releaseMouse();
        if (!wasScrub) {
            enterTextEditMode();
        } else {
            emit editingFinished();
        }
        event->accept();
        return;
    }
    QSpinBox::mouseReleaseEvent(event);
}

bool ScrubSpinBox::eventFilter(QObject* watched, QEvent* event) {
    if (watched == lineEdit()) {
        if (event->type() == QEvent::Wheel && !m_textEditMode) {
            event->ignore();
            return true;
        }
        if (!m_textEditMode) {
            if (event->type() == QEvent::MouseButtonPress) {
                auto* me = static_cast<QMouseEvent*>(event);
                if (me->button() == Qt::LeftButton) {
                    mousePressEvent(me);
                    return true;
                }
            } else if (event->type() == QEvent::MouseMove && m_pressed) {
                mouseMoveEvent(static_cast<QMouseEvent*>(event));
                return true;
            } else if (event->type() == QEvent::MouseButtonRelease && m_pressed) {
                mouseReleaseEvent(static_cast<QMouseEvent*>(event));
                return true;
            } else if (event->type() == QEvent::MouseButtonDblClick) {
                enterTextEditMode();
                return true;
            }
        } else if (event->type() == QEvent::FocusOut) {
            commitTextEditMode();
        }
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
