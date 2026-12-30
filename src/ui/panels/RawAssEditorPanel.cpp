#include "ui/panels/RawAssEditorPanel.hpp"

#include "core/KaraokeEngine.hpp"
#include "core/KaraokeFxEngine.hpp"
#include "core/OverrideTag.hpp"
#include "ui/models/UndoCommands.hpp"
#include "ui/widgets/NleWidgets.hpp"

#include <QApplication>
#include <QColor>
#include <QEvent>
#include <QHBoxLayout>
#include <QPainter>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextLayout>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <string>

namespace aegicut::ui {

namespace {

bool hasActiveImePreedit(const QPlainTextEdit* edit) {
    if (!edit) {
        return false;
    }
    const QTextBlock block = edit->textCursor().block();
    return block.isValid() && block.layout() && !block.layout()->preeditAreaText().isEmpty();
}

std::u32string qstringToU32(const QString& s) {
    const QList<uint> ucs4 = s.toUcs4();
    std::u32string out;
    out.reserve(static_cast<size_t>(ucs4.size()));
    for (const uint cp : ucs4) {
        out.push_back(static_cast<char32_t>(cp));
    }
    return out;
}

std::string u32SliceToUtf8(const std::u32string& s, size_t pos, size_t count) {
    if (count == 0 || pos >= s.size()) {
        return {};
    }
    const size_t clamped = std::min(count, s.size() - pos);
    return QString::fromUcs4(s.data() + pos, static_cast<qsizetype>(clamped)).toStdString();
}

} // namespace

// ---------------- FixedBadgeLabel ----------------

FixedBadgeLabel::FixedBadgeLabel(const QString& text, int fixedW, int fixedH, QWidget* parent)
    : QLabel(text, parent) {
    setFixedSize(fixedW, fixedH);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setAlignment(Qt::AlignCenter);
}

void FixedBadgeLabel::setBadge(const QString& newText, BadgeLevel level) {
    const bool changed = (text() != newText) || (m_level != level);
    if (!changed) {
        return;
    }
    m_level = level;
    // Update stored QLabel text without triggering parent layout geometry invalidation
    QLabel::setText(newText);
    update();
}

void FixedBadgeLabel::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    QColor bg, border, fg;
    switch (m_level) {
        case BadgeLevel::Error:
            bg = QColor(51, 28, 32);
            border = QColor(107, 45, 54);
            fg = QColor(240, 118, 128);
            break;
        case BadgeLevel::Warn:
            bg = QColor(45, 37, 24);
            border = QColor(92, 73, 34);
            fg = QColor(255, 178, 36);
            break;
        case BadgeLevel::Info:
            bg = QColor(33, 36, 48);
            border = QColor(46, 51, 70);
            fg = QColor(180, 199, 228);
            break;
        case BadgeLevel::Ok:
        default:
            bg = QColor(25, 41, 34);
            border = QColor(40, 71, 56);
            fg = QColor(123, 214, 162);
            break;
    }

    p.setPen(QPen(border, 1.0));
    p.setBrush(bg);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 3.0, 3.0);

    QFont f = font();
    f.setPointSizeF(8.5);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.setPen(fg);
    p.drawText(rect().adjusted(3, 0, -3, 0), Qt::AlignCenter, text());
}

AssSyntaxHighlighter::AssSyntaxHighlighter(QTextDocument* parent)
    : QSyntaxHighlighter(parent) {}

void AssSyntaxHighlighter::highlightBlock(const QString& text) {
    QTextCharFormat braceFmt;
    braceFmt.setForeground(QColor(135, 195, 255));
    braceFmt.setFontWeight(QFont::Bold);

    QTextCharFormat tagFmt;
    tagFmt.setForeground(QColor(77, 166, 255));

    QTextCharFormat escapeFmt;
    escapeFmt.setForeground(QColor(198, 120, 221));
    escapeFmt.setFontWeight(QFont::Bold);

    QTextCharFormat errorFmt;
    errorFmt.setForeground(QColor(235, 95, 95));
    errorFmt.setUnderlineStyle(QTextCharFormat::WaveUnderline);

    // Highlight \N, \n, \h escapes
    static const QRegularExpression escapeRe(QStringLiteral(R"(\\[Nnh])"));
    auto escIt = escapeRe.globalMatch(text);
    while (escIt.hasNext()) {
        const auto m = escIt.next();
        setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), escapeFmt);
    }

    // Highlight {...} blocks
    int pos = 0;
    while (pos < text.size()) {
        const int open = static_cast<int>(text.indexOf(QLatin1Char('{'), pos));
        if (open < 0) {
            break;
        }
        const int close = static_cast<int>(text.indexOf(QLatin1Char('}'), open + 1));
        if (close < 0) {
            setFormat(open, static_cast<int>(text.size()) - open, errorFmt);
            break;
        }
        setFormat(open, 1, braceFmt);
        setFormat(open + 1, close - open - 1, tagFmt);
        setFormat(close, 1, braceFmt);
        pos = close + 1;
    }
}

RawAssEditorPanel::RawAssEditorPanel(
    SubtitleTableModel* model,
    QUndoStack* undoStack,
    QWidget* parent
)
    : QWidget(parent), m_model(model), m_undoStack(undoStack) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(5);

    // Row 1: Mode toggle + Comment + Fixed-width status badges (zero reflow on CPS/tag updates!)
    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(6);

    auto* modeGroup = new QButtonGroup(this);
    modeGroup->setExclusive(true);

    m_cleanModeBtn = new QPushButton(QStringLiteral("Text"), this);
    m_cleanModeBtn->setProperty("modeToggle", true);
    m_cleanModeBtn->setCheckable(true);
    m_cleanModeBtn->setChecked(true);
    m_cleanModeBtn->setToolTip(QStringLiteral("Clean Dialogue Editor — edit spoken text without {\\override} clutter (preserves leading style tags)"));

    m_rawModeBtn = new QPushButton(QStringLiteral("Raw ASS"), this);
    m_rawModeBtn->setProperty("modeToggle", true);
    m_rawModeBtn->setCheckable(true);
    m_rawModeBtn->setToolTip(QStringLiteral("Raw ASS Markup Editor — full syntax-highlighted {\\override} tag editing"));

    modeGroup->addButton(m_cleanModeBtn);
    modeGroup->addButton(m_rawModeBtn);

    m_commentCheck = new QCheckBox(QStringLiteral("Comment"), this);

    m_refToggleBtn = new QPushButton(QStringLiteral("Ref"), this);
    m_refToggleBtn->setCheckable(true);
    m_refToggleBtn->setProperty("compact", true);
    m_refToggleBtn->setToolTip(QStringLiteral("Toggle Translation Reference — shows previous line above editor for context/translation"));

    auto* lineBreakBtn = new QPushButton(QStringLiteral("\\N"), this);
    lineBreakBtn->setProperty("compact", true);
    lineBreakBtn->setFixedWidth(28);
    lineBreakBtn->setToolTip(QStringLiteral("Insert ASS hard line break (\\N) at cursor"));

    m_validationLabel = new FixedBadgeLabel(QStringLiteral("Tags OK"), 78, 20, this);
    m_cpsLabel = new FixedBadgeLabel(QStringLiteral("0.0 CPS"), 68, 20, this);
    m_cplLabel = new FixedBadgeLabel(QStringLiteral("0 CPL • 1L"), 76, 20, this);
    m_cplLabel->setToolTip(QStringLiteral("Max Characters Per Line (CPL) and wrapped line count (target <= 42 CPL, <= 2L)"));

    topBar->addWidget(m_cleanModeBtn);
    topBar->addWidget(m_rawModeBtn);
    topBar->addSpacing(2);
    topBar->addWidget(m_commentCheck);
    topBar->addWidget(m_refToggleBtn);
    topBar->addWidget(lineBreakBtn);
    topBar->addStretch();
    topBar->addWidget(m_validationLabel);
    topBar->addWidget(m_cpsLabel);
    topBar->addWidget(m_cplLabel);

    // Row 2a: Timing strip (generous 98px monospace Start/End so 0:00:05.74 never clips!)
    auto* timingBar = new QHBoxLayout();
    timingBar->setSpacing(4);

    m_layerSpin = new QSpinBox(this);
    m_layerSpin->setRange(0, 999);
    m_layerSpin->setPrefix(QStringLiteral("L"));
    m_layerSpin->setFixedWidth(48);
    m_layerSpin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_layerSpin->setKeyboardTracking(false);
    installWheelScrollGuard(m_layerSpin);
    m_layerSpin->setToolTip(QStringLiteral("ASS Layer (higher layers render on top)"));

    m_startEdit = new QLineEdit(this);
    m_startEdit->setPlaceholderText(QStringLiteral("0:00:00.00"));
    m_startEdit->setFixedWidth(98);
    m_startEdit->setAlignment(Qt::AlignCenter);
    m_startEdit->setProperty("mono", true);

    auto* arrowLbl = new QLabel(QStringLiteral("→"), this);
    arrowLbl->setObjectName(QStringLiteral("subtleLabel"));

    m_endEdit = new QLineEdit(this);
    m_endEdit->setPlaceholderText(QStringLiteral("0:00:05.00"));
    m_endEdit->setFixedWidth(98);
    m_endEdit->setAlignment(Qt::AlignCenter);
    m_endEdit->setProperty("mono", true);

    m_durationLabel = new QLabel(QStringLiteral("0.00s"), this);
    m_durationLabel->setObjectName(QStringLiteral("subtleLabel"));
    m_durationLabel->setFixedWidth(52);
    m_durationLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    timingBar->addWidget(m_layerSpin);
    timingBar->addWidget(m_startEdit);
    timingBar->addWidget(arrowLbl);
    timingBar->addWidget(m_endEdit);
    timingBar->addWidget(m_durationLabel);
    timingBar->addStretch();

    // Row 2b: Style + Edit Style + Actor metadata (plenty of breathing room, zero overlap)
    auto* styleActorBar = new QHBoxLayout();
    styleActorBar->setSpacing(4);

    auto* styleLbl = new QLabel(QStringLiteral("Style"), this);
    styleLbl->setObjectName(QStringLiteral("subtleLabel"));

    m_styleCombo = new QComboBox(this);
    m_styleCombo->setEditable(true);
    m_styleCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_styleCombo->setMinimumContentsLength(6);
    installWheelScrollGuard(m_styleCombo);
    if (m_styleCombo->lineEdit()) {
        m_styleCombo->lineEdit()->setPlaceholderText(QStringLiteral("Style"));
    }

    auto* editStyleBtn = new QPushButton(QStringLiteral("Styles..."), this);
    editStyleBtn->setProperty("compact", true);
    editStyleBtn->setToolTip(QStringLiteral("Open Style Manager to edit fonts, colors, outline, and shadow globally"));
    connect(editStyleBtn, &QPushButton::clicked, this, &RawAssEditorPanel::styleManagerRequested);

    auto* actorLbl = new QLabel(QStringLiteral("Actor"), this);
    actorLbl->setObjectName(QStringLiteral("subtleLabel"));

    m_actorEdit = new QLineEdit(this);
    m_actorEdit->setPlaceholderText(QStringLiteral("Speaker / Tag"));
    m_actorEdit->setMinimumWidth(64);

    styleActorBar->addWidget(styleLbl);
    styleActorBar->addWidget(m_styleCombo, 1);
    styleActorBar->addWidget(editStyleBtn);
    styleActorBar->addSpacing(4);
    styleActorBar->addWidget(actorLbl);
    styleActorBar->addWidget(m_actorEdit, 1);

    // Optional Translation Reference bar (hidden by default; visible when Ref toggled or in Review workspace)
    m_refLabel = new QLabel(this);
    m_refLabel->setObjectName(QStringLiteral("translationRefBar"));
    m_refLabel->setWordWrap(true);
    m_refLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_refLabel->setFixedHeight(32);
    m_refLabel->setVisible(false);

    // Subtle fixed-height karaoke protection bar (shown only when viewing a \k-timed line in Clean Text mode)
    m_karaokeGuardLabel = new QLabel(
        QStringLiteral("Karaoke \\k timing active — switch to Karaoke tab or Raw ASS to edit syllables without losing timing."),
        this
    );
    m_karaokeGuardLabel->setObjectName(QStringLiteral("translationRefBar"));
    m_karaokeGuardLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_karaokeGuardLabel->setFixedHeight(22);
    m_karaokeGuardLabel->setVisible(false);

    root->addLayout(topBar);
    root->addLayout(timingBar);
    root->addLayout(styleActorBar);
    root->addWidget(m_refLabel);
    root->addWidget(m_karaokeGuardLabel);

    // Stacked editor: Page 0 = Clean Dialogue Text, Page 1 = Raw ASS Syntax Editor
    m_editorStack = new QStackedWidget(this);

    m_cleanTextEdit = new QPlainTextEdit(m_editorStack);
    m_cleanTextEdit->setPlaceholderText(QStringLiteral("Type subtitle dialogue... (Enter = \\N • Tab: Next Line • Ctrl+Enter: Commit & Next • Esc: Timeline)"));
    m_cleanTextEdit->setMinimumHeight(56);
    m_cleanTextEdit->setUndoRedoEnabled(false);

    m_textEdit = new QPlainTextEdit(m_editorStack);
    m_textEdit->setPlaceholderText(QStringLiteral("Raw ASS dialogue and {\\override} tags... (Tab: Next Line • Esc: Timeline)"));
    m_textEdit->setMinimumHeight(56);
    // Let application QUndoStack own Undo/Redo so Ctrl+Z / Ctrl+Shift+Z stay 100% consistent
    m_textEdit->setUndoRedoEnabled(false);
    m_highlighter = new AssSyntaxHighlighter(m_textEdit->document());

    m_editorStack->addWidget(m_cleanTextEdit);
    m_editorStack->addWidget(m_textEdit);
    m_editorStack->setCurrentIndex(0);

    root->addWidget(m_editorStack, 1);

    refreshStyleOptions();

    // Track focus across editor inputs so SubtitleGridPanel can pin the actively edited row under active filters
    m_cleanTextEdit->installEventFilter(this);
    m_textEdit->installEventFilter(this);
    m_startEdit->installEventFilter(this);
    m_endEdit->installEventFilter(this);
    m_actorEdit->installEventFilter(this);
    m_layerSpin->installEventFilter(this);
    m_styleCombo->installEventFilter(this);
    if (m_styleCombo->lineEdit()) {
        m_styleCombo->lineEdit()->installEventFilter(this);
    }

    connect(m_cleanModeBtn, &QPushButton::clicked, this, [this]() { setEditorMode(SubtitleEditorMode::CleanText); });
    connect(m_rawModeBtn, &QPushButton::clicked, this, [this]() { setEditorMode(SubtitleEditorMode::RawAss); });
    connect(m_refToggleBtn, &QPushButton::toggled, this, &RawAssEditorPanel::setTranslationReferenceVisible);
    connect(lineBreakBtn, &QPushButton::clicked, this, &RawAssEditorPanel::insertLineBreak);
    connect(m_cleanTextEdit, &QPlainTextEdit::textChanged, this, &RawAssEditorPanel::commitCleanTextChange);
    connect(m_textEdit, &QPlainTextEdit::textChanged, this, &RawAssEditorPanel::commitTextChange);
    connect(m_commentCheck, &QCheckBox::toggled, this, [this](bool) { commitMetadataChange(); });
    connect(m_layerSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this](int) { commitMetadataChange(); });
    connect(m_startEdit, &QLineEdit::editingFinished, this, &RawAssEditorPanel::commitMetadataChange);
    connect(m_endEdit, &QLineEdit::editingFinished, this, &RawAssEditorPanel::commitMetadataChange);
    connect(m_styleCombo, qOverload<int>(&QComboBox::activated), this, [this](int) { commitMetadataChange(); });
    if (m_styleCombo->lineEdit()) {
        connect(m_styleCombo->lineEdit(), &QLineEdit::editingFinished, this, &RawAssEditorPanel::commitMetadataChange);
    }
    connect(m_actorEdit, &QLineEdit::editingFinished, this, &RawAssEditorPanel::commitMetadataChange);

    if (m_model) {
        connect(m_model, &SubtitleTableModel::eventModified, this, [this](int row) {
            if (row == m_activeRow || (m_showRef && row == m_activeRow - 1)) {
                refreshFromModel();
            }
        });
        connect(m_model, &SubtitleTableModel::documentReset, this, [this]() {
            refreshStyleOptions();
            refreshFromModel();
        });
    }
}

void RawAssEditorPanel::refreshStyleOptions() {
    if (!m_styleCombo || !m_model) {
        return;
    }
    const QString prev = m_styleCombo->currentText();
    const QSignalBlocker b(m_styleCombo);
    m_styleCombo->clear();
    for (const auto& s : m_model->document().styles()) {
        m_styleCombo->addItem(QString::fromStdString(s.name));
    }
    if (m_styleCombo->count() == 0) {
        m_styleCombo->addItem(QStringLiteral("Default"));
    }
    if (!prev.isEmpty()) {
        m_styleCombo->setCurrentText(prev);
    }
}

void RawAssEditorPanel::setTranslationReferenceVisible(bool visible) {
    m_showRef = visible;
    if (m_refToggleBtn) {
        const QSignalBlocker b(m_refToggleBtn);
        m_refToggleBtn->setChecked(visible);
    }
    if (m_refLabel) {
        m_refLabel->setVisible(visible);
        if (visible) {
            updateTranslationReference();
        }
    }
}

void RawAssEditorPanel::insertLineBreak() {
    QPlainTextEdit* editor = activeTextEdit();
    if (!editor || !isEnabled()) {
        return;
    }
    editor->insertPlainText(m_mode == SubtitleEditorMode::CleanText ? QStringLiteral("\n") : QStringLiteral("\\N"));
    editor->setFocus();
}

void RawAssEditorPanel::updateTranslationReference() {
    if (!m_refLabel || !m_showRef) {
        return;
    }
    if (!m_model || m_activeRow <= 0) {
        m_refLabel->setText(QStringLiteral("Prev: —"));
        return;
    }
    if (const auto* prev = m_model->eventAt(m_activeRow - 1)) {
        const QString prevText = QString::fromStdString(prev->visibleText()).replace(QStringLiteral("\\N"), QStringLiteral(" / "));
        m_refLabel->setText(QStringLiteral("Prev #%1: %2").arg(m_activeRow).arg(prevText.isEmpty() ? QStringLiteral("(empty)") : prevText));
    } else {
        m_refLabel->setText(QStringLiteral("Prev: —"));
    }
}

bool RawAssEditorPanel::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut) {
        updateEditingPinState();
    }
    return QWidget::eventFilter(watched, event);
}

void RawAssEditorPanel::updateEditingPinState() {
    QWidget* fw = QApplication::focusWidget();
    const bool insidePanel = (fw != nullptr && (fw == this || isAncestorOf(fw)));
    const int nextPin = (insidePanel && m_activeRow >= 0 && isEnabled()) ? m_activeRow : -1;
    if (nextPin != m_pinnedEditingRow) {
        m_pinnedEditingRow = nextPin;
        emit editingActiveRowChanged(m_pinnedEditingRow);
    }
}

void RawAssEditorPanel::setActiveRow(int row) {
    m_activeRow = row;
    refreshFromModel();
    updateEditingPinState();
}

void RawAssEditorPanel::setEditorMode(SubtitleEditorMode mode) {
    m_mode = mode;
    if (m_cleanModeBtn && m_rawModeBtn) {
        const QSignalBlocker b1(m_cleanModeBtn);
        const QSignalBlocker b2(m_rawModeBtn);
        m_cleanModeBtn->setChecked(mode == SubtitleEditorMode::CleanText);
        m_rawModeBtn->setChecked(mode == SubtitleEditorMode::RawAss);
    }
    if (m_editorStack) {
        m_editorStack->setCurrentIndex(mode == SubtitleEditorMode::CleanText ? 0 : 1);
    }
    if (m_karaokeGuardLabel && m_model) {
        const auto* ev = m_model->eventAt(m_activeRow);
        m_karaokeGuardLabel->setVisible(
            ev && mode == SubtitleEditorMode::CleanText && core::eventHasKaraokeTags(ev->text)
        );
    }
}

void RawAssEditorPanel::focusTextEditor(bool selectAll) {
    QPlainTextEdit* editor = activeTextEdit();
    if (!editor || !isEnabled()) {
        return;
    }
    editor->setFocus(Qt::ShortcutFocusReason);
    if (selectAll) {
        editor->selectAll();
    } else {
        auto c = editor->textCursor();
        c.movePosition(QTextCursor::End);
        editor->setTextCursor(c);
    }
}

void RawAssEditorPanel::refreshFromModel() {
    m_syncing = true;
    const QSignalBlocker b1(m_commentCheck);
    const QSignalBlocker b2(m_layerSpin);
    const QSignalBlocker b3(m_startEdit);
    const QSignalBlocker b4(m_endEdit);
    const QSignalBlocker b5(m_styleCombo);
    const QSignalBlocker b6(m_actorEdit);
    const QSignalBlocker b7(m_textEdit);
    const QSignalBlocker b8(m_cleanTextEdit);

    const auto* ev = m_model ? m_model->eventAt(m_activeRow) : nullptr;
    setEnabled(ev != nullptr);
    if (!ev) {
        m_textEdit->clear();
        m_cleanTextEdit->clear();
        if (m_durationLabel) m_durationLabel->setText(QStringLiteral("0.00s"));
        if (m_karaokeGuardLabel) m_karaokeGuardLabel->setVisible(false);
        updateTranslationReference();
        m_syncing = false;
        updateEditingPinState();
        return;
    }

    m_commentCheck->setChecked(ev->type == core::AssEventType::Comment);
    m_layerSpin->setValue(ev->layer);
    m_startEdit->setText(QString::fromStdString(ev->start.toString()));
    m_endEdit->setText(QString::fromStdString(ev->end.toString()));
    if (m_durationLabel) {
        const double durSec = static_cast<double>(std::max<int64_t>(0, ev->durationMs())) / 1000.0;
        m_durationLabel->setText(QStringLiteral("%1s").arg(durSec, 0, 'f', 2));
    }
    const QString evStyle = QString::fromStdString(ev->style);
    if (m_styleCombo) {
        if (!evStyle.isEmpty() && m_styleCombo->findText(evStyle) < 0) {
            m_styleCombo->addItem(evStyle);
        }
        m_styleCombo->setCurrentText(evStyle);
    }
    m_actorEdit->setText(QString::fromStdString(ev->actor));

    const QString newRaw = QString::fromStdString(ev->text);
    if (m_commitSource != ActiveCommitSource::RawEdit &&
        !hasActiveImePreedit(m_textEdit) &&
        m_textEdit->toPlainText() != newRaw) {
        const int oldCursor = m_textEdit->textCursor().position();
        m_textEdit->setPlainText(newRaw);
        auto cursor = m_textEdit->textCursor();
        cursor.setPosition(std::min(oldCursor, static_cast<int>(newRaw.size())));
        m_textEdit->setTextCursor(cursor);
    }

    // Clean text view displays visible dialogue (converts \N to real line breaks for natural editing).
    // Protect timed \k lines AND mid-line inline override blocks from accidental tag wiping in Clean Text mode!
    const bool hasKaraoke = core::eventHasKaraokeTags(ev->text);
    const auto rtCheck = ev->richText();
    bool hasMidlineOverrides = false;
    for (size_t si = 1; si < rtCheck.segments().size(); ++si) {
        if (rtCheck.segments()[si].isOverrideBlock) {
            hasMidlineOverrides = true;
            break;
        }
    }
    if (m_cleanTextEdit) {
        m_cleanTextEdit->setReadOnly(hasKaraoke);
    }
    if (m_karaokeGuardLabel) {
        if (hasKaraoke) {
            m_karaokeGuardLabel->setText(QStringLiteral(
                "Karaoke \\k timing active — edit syllables in Karaoke Studio or switch to Raw ASS."
            ));
            m_karaokeGuardLabel->setVisible(m_mode == SubtitleEditorMode::CleanText);
        } else if (hasMidlineOverrides) {
            m_karaokeGuardLabel->setText(QStringLiteral(
                "Mid-line {\\tags} present — switch to Raw ASS to edit inline formatting safely."
            ));
            m_karaokeGuardLabel->setVisible(m_mode == SubtitleEditorMode::CleanText);
        } else {
            m_karaokeGuardLabel->setVisible(false);
        }
    }

    QString newClean = QString::fromStdString(ev->visibleText());
    newClean.replace(QStringLiteral("\\N"), QStringLiteral("\n"));
    if (m_commitSource != ActiveCommitSource::CleanEdit &&
        !hasActiveImePreedit(m_cleanTextEdit) &&
        m_cleanTextEdit->toPlainText() != newClean) {
        const int oldCursor = m_cleanTextEdit->textCursor().position();
        m_cleanTextEdit->setPlainText(newClean);
        auto cursor = m_cleanTextEdit->textCursor();
        cursor.setPosition(std::min(oldCursor, static_cast<int>(newClean.size())));
        m_cleanTextEdit->setTextCursor(cursor);
    }

    updateStatusIndicators(*ev);
    updateTranslationReference();
    m_syncing = false;
}

void RawAssEditorPanel::commitCleanTextChange() {
    if (m_syncing || !m_model || !m_undoStack) {
        return;
    }
    const auto* current = m_model->eventAt(m_activeRow);
    if (!current || core::eventHasKaraokeTags(current->text)) {
        return;
    }

    QString clean = m_cleanTextEdit->toPlainText();
    // Safely escape literal ASS override delimiters '{' / '}' typed in Clean Text mode
    // so spoken dialogue is never swallowed as an override block or turned into an unclosed brace.
    const bool hadBraces = clean.contains(QLatin1Char('{')) || clean.contains(QLatin1Char('}'));
    if (hadBraces) {
        if (!hasActiveImePreedit(m_cleanTextEdit)) {
            m_syncing = true;
            const QSignalBlocker b(m_cleanTextEdit);
            QTextCursor savedCur = m_cleanTextEdit->textCursor();
            const int savedPos = savedCur.position();
            QTextCursor scan(m_cleanTextEdit->document());
            scan.beginEditBlock();
            for (int i = static_cast<int>(clean.size()) - 1; i >= 0; --i) {
                if (clean[i] == QLatin1Char('{') || clean[i] == QLatin1Char('}')) {
                    scan.setPosition(i);
                    scan.setPosition(i + 1, QTextCursor::KeepAnchor);
                    scan.insertText(clean[i] == QLatin1Char('{')
                                        ? QString(QChar(u'\uFF5B'))
                                        : QString(QChar(u'\uFF5D')));
                }
            }
            scan.endEditBlock();
            const int newLen = static_cast<int>(m_cleanTextEdit->toPlainText().size());
            savedCur.setPosition(std::clamp(savedPos, 0, newLen));
            m_cleanTextEdit->setTextCursor(savedCur);
            m_syncing = false;
            clean = m_cleanTextEdit->toPlainText();
        } else {
            clean.replace(QLatin1Char('{'), QChar(u'\uFF5B'));
            clean.replace(QLatin1Char('}'), QChar(u'\uFF5D'));
        }
    }

    clean.replace(QStringLiteral("\r\n"), QStringLiteral("\\N"));
    clean.replace(QLatin1Char('\n'), QStringLiteral("\\N"));
    clean.replace(QLatin1Char('\r'), QStringLiteral("\\N"));

    // Preserve leading non-karaoke override tags AND any mid-line inline override blocks
    // (never silently wipe mid-sentence {\i1}...{\i0} or color blocks in Clean Text mode!).
    const auto rt = current->richText();
    bool hasMidlineOverrides = false;
    for (size_t si = 1; si < rt.segments().size(); ++si) {
        if (rt.segments()[si].isOverrideBlock) {
            hasMidlineOverrides = true;
            break;
        }
    }
    std::string rebuilt;
    if (!hasMidlineOverrides) {
        std::string leadingBlock;
        if (!rt.segments().empty() && rt.segments().front().isOverrideBlock) {
            leadingBlock = core::stripKaraokeTags(rt.segments().front().serialize());
        }
        rebuilt = leadingBlock + clean.toStdString();
    } else {
        // Re-splice clean text across existing non-override text spans using Unicode codepoint
        // (UCS-4) offsets so multi-byte UTF-8 and UTF-16 surrogate pairs are never split mid-character.
        const std::string oldPlainUtf8 = current->visibleText();
        const QString oldPlainQ = QString::fromUtf8(oldPlainUtf8.data(), static_cast<qsizetype>(oldPlainUtf8.size()));
        const std::u32string oldCp = qstringToU32(oldPlainQ);
        const std::u32string newCp = qstringToU32(clean);
        if (newCp == oldCp) {
            return;
        }

        size_t prefixLen = 0;
        while (prefixLen < oldCp.size() && prefixLen < newCp.size() && oldCp[prefixLen] == newCp[prefixLen]) {
            ++prefixLen;
        }
        size_t suffixLen = 0;
        while (suffixLen < (oldCp.size() - prefixLen) &&
               suffixLen < (newCp.size() - prefixLen) &&
               oldCp[oldCp.size() - 1 - suffixLen] == newCp[newCp.size() - 1 - suffixLen]) {
            ++suffixLen;
        }
        const size_t editOldStart = prefixLen;
        const size_t editOldEnd = oldCp.size() - suffixLen;
        const std::string inserted = u32SliceToUtf8(newCp, prefixLen, newCp.size() - prefixLen - suffixLen);

        size_t plainCursor = 0;
        bool insertedEmitted = false;
        int drawingScale = 0;
        for (const auto& seg : rt.segments()) {
            if (seg.isOverrideBlock) {
                for (const auto& tag : seg.tags) {
                    if (!tag.isComment && tag.name == "p") {
                        bool ok = false;
                        const double pv = QString::fromStdString(tag.value).trimmed().toDouble(&ok);
                        drawingScale = ok ? static_cast<int>(std::lround(pv)) : 0;
                    }
                }
                rebuilt += seg.serialize();
                continue;
            }
            if (drawingScale > 0) {
                rebuilt += seg.text;
                continue;
            }

            const QString segQ = QString::fromUtf8(seg.text.data(), static_cast<qsizetype>(seg.text.size()));
            const std::u32string segCp = qstringToU32(segQ);
            const size_t segStart = plainCursor;
            const size_t segEnd = plainCursor + segCp.size();
            plainCursor = segEnd;

            if (segEnd <= editOldStart) {
                rebuilt += seg.text;
            } else if (segStart >= editOldEnd) {
                if (!insertedEmitted) {
                    rebuilt += inserted;
                    insertedEmitted = true;
                }
                rebuilt += seg.text;
            } else {
                if (segStart < editOldStart) {
                    rebuilt += u32SliceToUtf8(segCp, 0, editOldStart - segStart);
                }
                if (!insertedEmitted) {
                    rebuilt += inserted;
                    insertedEmitted = true;
                }
                if (segEnd > editOldEnd) {
                    rebuilt += u32SliceToUtf8(segCp, editOldEnd - segStart, segEnd - editOldEnd);
                }
            }
        }
        if (!insertedEmitted) {
            rebuilt += inserted;
        }
    }

    core::AssEvent updated = *current;
    updated.text = std::move(rebuilt);
    if (updated.text == current->text) {
        return;
    }

    updateStatusIndicators(updated);
    m_commitSource = ActiveCommitSource::CleanEdit;
    m_undoStack->push(new EditEventCommand(
        m_model,
        m_activeRow,
        *current,
        updated,
        QStringLiteral("Edit Subtitle Text"),
        EditMergeGroup::RawText
    ));
    m_commitSource = ActiveCommitSource::None;

    if (hadBraces && m_karaokeGuardLabel && m_mode == SubtitleEditorMode::CleanText) {
        m_karaokeGuardLabel->setText(QStringLiteral(
            "Literal { } escaped to fullwidth ｛ ｝ in Text mode (use Raw ASS for {\\override} tags)."
        ));
        m_karaokeGuardLabel->setVisible(true);
    }
}

void RawAssEditorPanel::commitTextChange() {
    if (m_syncing || !m_model || !m_undoStack) {
        return;
    }
    const auto* current = m_model->eventAt(m_activeRow);
    if (!current) {
        return;
    }

    // ASS events are single-line; normalize any accidental newline to \N via QTextCursor
    // (never setPlainText, which destroys active IME compositions and document state).
    QString raw = m_textEdit->toPlainText();
    const bool hadNewline = raw.contains(QLatin1Char('\n')) || raw.contains(QLatin1Char('\r'));
    if (hadNewline) {
        if (!hasActiveImePreedit(m_textEdit)) {
            m_syncing = true;
            const QSignalBlocker b(m_textEdit);
            QTextCursor savedCur = m_textEdit->textCursor();
            const int savedPos = savedCur.position();
            int adjustedCursor = savedPos;

            QTextCursor scan(m_textEdit->document());
            scan.beginEditBlock();
            for (int i = static_cast<int>(raw.size()) - 1; i >= 0; --i) {
                if (raw[i] == QLatin1Char('\n') || raw[i] == QLatin1Char('\r')) {
                    int spanStart = i;
                    int spanLen = 1;
                    if (raw[i] == QLatin1Char('\n') && i > 0 && raw[i - 1] == QLatin1Char('\r')) {
                        spanStart = i - 1;
                        spanLen = 2;
                        --i;
                    }
                    scan.setPosition(spanStart);
                    scan.setPosition(spanStart + spanLen, QTextCursor::KeepAnchor);
                    scan.insertText(QStringLiteral("\\N"));
                    const int delta = 2 - spanLen;
                    if (spanStart < savedPos) {
                        if (savedPos < spanStart + spanLen) {
                            adjustedCursor = spanStart + 2;
                        } else {
                            adjustedCursor += delta;
                        }
                    }
                }
            }
            scan.endEditBlock();

            raw = m_textEdit->toPlainText();
            savedCur.setPosition(std::clamp(adjustedCursor, 0, static_cast<int>(raw.size())));
            m_textEdit->setTextCursor(savedCur);
            m_syncing = false;
        } else {
            raw.replace(QStringLiteral("\r\n"), QStringLiteral("\\N"));
            raw.replace(QLatin1Char('\n'), QStringLiteral("\\N"));
            raw.replace(QLatin1Char('\r'), QStringLiteral("\\N"));
        }
    }

    core::AssEvent updated = *current;
    updated.text = raw.toStdString();
    if (updated.text == current->text) {
        return;
    }

    updateStatusIndicators(updated);
    m_commitSource = ActiveCommitSource::RawEdit;
    m_undoStack->push(new EditEventCommand(
        m_model,
        m_activeRow,
        *current,
        updated,
        QStringLiteral("Edit Subtitle Text"),
        EditMergeGroup::RawText
    ));
    m_commitSource = ActiveCommitSource::None;
}

void RawAssEditorPanel::commitMetadataChange() {
    if (m_syncing || !m_model || !m_undoStack) {
        return;
    }
    const auto* current = m_model->eventAt(m_activeRow);
    if (!current) {
        return;
    }

    core::AssEvent updated = *current;
    updated.type = m_commentCheck->isChecked() ? core::AssEventType::Comment : core::AssEventType::Dialogue;
    updated.layer = m_layerSpin->value();
    bool startInvalid = false;
    bool endInvalid = false;
    if (const auto s = core::AssTime::parseFlexible(m_startEdit->text().toStdString())) {
        updated.start = *s;
    } else {
        startInvalid = true;
    }
    if (const auto e = core::AssTime::parseFlexible(m_endEdit->text().toStdString())) {
        updated.end = *e;
    } else {
        endInvalid = true;
    }
    if (updated.end < updated.start) {
        updated.end = updated.start;
    }
    updated.style = m_styleCombo ? m_styleCombo->currentText().trimmed().toStdString() : std::string();
    updated.actor = m_actorEdit->text().toStdString();

    // Revert malformed or clamped timestamps in the line edits immediately
    if (startInvalid || endInvalid ||
        m_endEdit->text() != QString::fromStdString(updated.end.toString())) {
        m_syncing = true;
        const QSignalBlocker b1(m_startEdit);
        const QSignalBlocker b2(m_endEdit);
        m_startEdit->setText(QString::fromStdString(updated.start.toString()));
        m_endEdit->setText(QString::fromStdString(updated.end.toString()));
        m_syncing = false;
    }

    if (updated.type == current->type &&
        updated.layer == current->layer &&
        updated.start == current->start &&
        updated.end == current->end &&
        updated.style == current->style &&
        updated.actor == current->actor) {
        return;
    }

    updateStatusIndicators(updated);
    m_undoStack->push(new EditEventCommand(
        m_model,
        m_activeRow,
        *current,
        updated,
        QStringLiteral("Edit Line Metadata"),
        EditMergeGroup::Metadata
    ));
}

void RawAssEditorPanel::updateStatusIndicators(const core::AssEvent& ev) {
    const double cps = ev.charactersPerSecond();
    const QString cpsText = QStringLiteral("%1 CPS").arg(cps, 0, 'f', 1);
    if (cps > kCpsErrorThreshold) {
        m_cpsLabel->setBadge(cpsText, BadgeLevel::Error);
    } else if (cps > kCpsWarnThreshold) {
        m_cpsLabel->setBadge(cpsText, BadgeLevel::Warn);
    } else {
        m_cpsLabel->setBadge(cpsText, BadgeLevel::Ok);
    }

    if (m_cplLabel) {
        const QString vis = QString::fromStdString(ev.visibleText());
        const QStringList lines = vis.split(QStringLiteral("\\N"), Qt::KeepEmptyParts);
        int maxCpl = 0;
        for (const QString& ln : lines) {
            maxCpl = std::max<int>(maxCpl, static_cast<int>(ln.size()));
        }
        const int lineCount = std::max<int>(1, static_cast<int>(lines.size()));
        const QString cplText = QStringLiteral("%1 CPL • %2L").arg(maxCpl).arg(lineCount);
        if (maxCpl > 50 || lineCount > 2) {
            m_cplLabel->setBadge(cplText, BadgeLevel::Error);
        } else if (maxCpl > 42) {
            m_cplLabel->setBadge(cplText, BadgeLevel::Warn);
        } else {
            m_cplLabel->setBadge(cplText, BadgeLevel::Ok);
        }
    }

    const auto rt = ev.richText();
    if (rt.hasUnclosedBraces()) {
        m_validationLabel->setBadge(QStringLiteral("Unclosed '{'"), BadgeLevel::Error);
    } else {
        m_validationLabel->setBadge(QStringLiteral("Tags OK"), BadgeLevel::Ok);
    }
}

} // namespace aegicut::ui
