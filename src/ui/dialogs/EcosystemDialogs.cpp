#include "ui/dialogs/EcosystemDialogs.hpp"

#include "core/AssTime.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <sstream>

namespace aegicut::ui {

namespace {

[[nodiscard]] size_t countWords(std::string_view plainText) {
    size_t words = 0;
    bool inWord = false;
    for (const char ch : plainText) {
        const bool isSpace = std::isspace(static_cast<unsigned char>(ch)) != 0;
        if (!isSpace && !inWord) {
            ++words;
            inWord = true;
        } else if (isSpace) {
            inWord = false;
        }
    }
    return words;
}

[[nodiscard]] std::vector<std::string> extractFnTags(std::string_view text) {
    std::vector<std::string> fonts;
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t openB = text.find('{', pos);
        if (openB == std::string_view::npos) break;
        const size_t closeB = text.find('}', openB + 1);
        if (closeB == std::string_view::npos) break;
        const std::string_view block = text.substr(openB + 1, closeB - openB - 1);

        size_t p = 0;
        while (p < block.size()) {
            const size_t hit = block.find("\\fn", p);
            if (hit == std::string_view::npos) break;
            const size_t nameStart = hit + 3;
            size_t nameEnd = block.find('\\', nameStart);
            if (nameEnd == std::string_view::npos) {
                nameEnd = block.size();
            }
            std::string_view fn = block.substr(nameStart, nameEnd - nameStart);
            while (!fn.empty() && std::isspace(static_cast<unsigned char>(fn.front()))) {
                fn.remove_prefix(1);
            }
            while (!fn.empty() && std::isspace(static_cast<unsigned char>(fn.back()))) {
                fn.remove_suffix(1);
            }
            if (!fn.empty()) {
                fonts.emplace_back(fn);
            }
            p = nameEnd;
        }
        pos = closeB + 1;
    }
    return fonts;
}

} // namespace

// ---------------------------------------------------------------------------
// 1. SelectLinesDialog
// ---------------------------------------------------------------------------

SelectLinesDialog::SelectLinesDialog(
    const core::AssDocument& doc,
    const std::vector<size_t>& currentSelection,
    QWidget* parent
)
    : QDialog(parent)
    , m_doc(doc)
    , m_currentSelection(currentSelection) {
    setWindowTitle(QStringLiteral("Select Lines"));
    setMinimumWidth(420);

    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout();

    m_fieldCombo = new QComboBox(this);
    m_fieldCombo->addItem(QStringLiteral("Text"), static_cast<int>(core::SelectionMatchField::Text));
    m_fieldCombo->addItem(QStringLiteral("Style"), static_cast<int>(core::SelectionMatchField::Style));
    m_fieldCombo->addItem(QStringLiteral("Actor"), static_cast<int>(core::SelectionMatchField::Actor));
    m_fieldCombo->addItem(QStringLiteral("Effect"), static_cast<int>(core::SelectionMatchField::Effect));
    m_fieldCombo->addItem(QStringLiteral("Layer"), static_cast<int>(core::SelectionMatchField::Layer));
    form->addRow(QStringLiteral("Field:"), m_fieldCombo);

    m_modeCombo = new QComboBox(this);
    m_modeCombo->addItem(QStringLiteral("Contains (Substring)"), static_cast<int>(core::SelectionMatchMode::Substring));
    m_modeCombo->addItem(QStringLiteral("Exact Match"), static_cast<int>(core::SelectionMatchMode::Exact));
    m_modeCombo->addItem(QStringLiteral("Regular Expression"), static_cast<int>(core::SelectionMatchMode::Regex));
    form->addRow(QStringLiteral("Mode:"), m_modeCombo);

    m_patternEdit = new QLineEdit(this);
    m_patternEdit->setPlaceholderText(QStringLiteral("Search text or pattern..."));
    form->addRow(QStringLiteral("Pattern:"), m_patternEdit);

    m_lineTypeCombo = new QComboBox(this);
    m_lineTypeCombo->addItem(QStringLiteral("Any (Dialogue & Comment)"), static_cast<int>(core::SelectionLineTypeFilter::Any));
    m_lineTypeCombo->addItem(QStringLiteral("Dialogue Only"), static_cast<int>(core::SelectionLineTypeFilter::DialogueOnly));
    m_lineTypeCombo->addItem(QStringLiteral("Comment Only"), static_cast<int>(core::SelectionLineTypeFilter::CommentOnly));
    form->addRow(QStringLiteral("Line Type:"), m_lineTypeCombo);

    m_setOpCombo = new QComboBox(this);
    m_setOpCombo->addItem(QStringLiteral("Set Selection"), static_cast<int>(core::SelectionSetOp::Set));
    m_setOpCombo->addItem(QStringLiteral("Add to Selection"), static_cast<int>(core::SelectionSetOp::Add));
    m_setOpCombo->addItem(QStringLiteral("Subtract from Selection"), static_cast<int>(core::SelectionSetOp::Subtract));
    m_setOpCombo->addItem(QStringLiteral("Intersect with Selection"), static_cast<int>(core::SelectionSetOp::Intersect));
    form->addRow(QStringLiteral("Action:"), m_setOpCombo);

    layout->addLayout(form);

    auto* flagsRow = new QHBoxLayout();
    m_caseCheck = new QCheckBox(QStringLiteral("Case Sensitive"), this);
    m_invertCheck = new QCheckBox(QStringLiteral("Invert Match"), this);
    flagsRow->addWidget(m_caseCheck);
    flagsRow->addWidget(m_invertCheck);
    flagsRow->addStretch();
    layout->addLayout(flagsRow);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

core::SelectionQuery SelectLinesDialog::query() const {
    core::SelectionQuery q;
    q.field = static_cast<core::SelectionMatchField>(m_fieldCombo->currentData().toInt());
    q.mode = static_cast<core::SelectionMatchMode>(m_modeCombo->currentData().toInt());
    q.pattern = m_patternEdit->text().toStdString();
    q.caseSensitive = m_caseCheck->isChecked();
    q.invertMatch = m_invertCheck->isChecked();
    q.lineType = static_cast<core::SelectionLineTypeFilter>(m_lineTypeCombo->currentData().toInt());
    q.setOp = static_cast<core::SelectionSetOp>(m_setOpCombo->currentData().toInt());
    return q;
}

std::vector<size_t> SelectLinesDialog::matchedRows() const {
    return core::applySelectionQuery(m_doc, m_currentSelection, query());
}

// ---------------------------------------------------------------------------
// 2. PasteOverDialog
// ---------------------------------------------------------------------------

PasteOverDialog::PasteOverDialog(QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("Paste Lines Over"));
    setMinimumWidth(340);

    auto* layout = new QVBoxLayout(this);
    auto* box = new QGroupBox(QStringLiteral("Fields to overwrite"), this);
    auto* grid = new QVBoxLayout(box);

    m_layerCheck = new QCheckBox(QStringLiteral("Layer"), box);
    m_startCheck = new QCheckBox(QStringLiteral("Start Time"), box);
    m_endCheck = new QCheckBox(QStringLiteral("End Time"), box);
    m_styleCheck = new QCheckBox(QStringLiteral("Style"), box);
    m_actorCheck = new QCheckBox(QStringLiteral("Actor / Name"), box);
    m_marginsCheck = new QCheckBox(QStringLiteral("Margins (L/R/V)"), box);
    m_effectCheck = new QCheckBox(QStringLiteral("Effect"), box);
    m_textCheck = new QCheckBox(QStringLiteral("Text"), box);
    m_textCheck->setChecked(true);

    for (QCheckBox* cb : {m_layerCheck, m_startCheck, m_endCheck, m_styleCheck,
                          m_actorCheck, m_marginsCheck, m_effectCheck, m_textCheck}) {
        grid->addWidget(cb);
    }
    layout->addWidget(box);

    auto* quickRow = new QHBoxLayout();
    auto* allBtn = new QPushButton(QStringLiteral("All"), this);
    auto* noneBtn = new QPushButton(QStringLiteral("None"), this);
    connect(allBtn, &QPushButton::clicked, this, [this]() {
        for (QCheckBox* cb : {m_layerCheck, m_startCheck, m_endCheck, m_styleCheck,
                              m_actorCheck, m_marginsCheck, m_effectCheck, m_textCheck}) {
            cb->setChecked(true);
        }
    });
    connect(noneBtn, &QPushButton::clicked, this, [this]() {
        for (QCheckBox* cb : {m_layerCheck, m_startCheck, m_endCheck, m_styleCheck,
                              m_actorCheck, m_marginsCheck, m_effectCheck, m_textCheck}) {
            cb->setChecked(false);
        }
    });
    quickRow->addWidget(allBtn);
    quickRow->addWidget(noneBtn);
    quickRow->addStretch();
    layout->addLayout(quickRow);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

PasteOverFieldMask PasteOverDialog::fieldMask() const {
    return PasteOverFieldMask{
        m_layerCheck->isChecked(),
        m_startCheck->isChecked(),
        m_endCheck->isChecked(),
        m_styleCheck->isChecked(),
        m_actorCheck->isChecked(),
        m_marginsCheck->isChecked(),
        m_effectCheck->isChecked(),
        m_textCheck->isChecked()
    };
}

// ---------------------------------------------------------------------------
// 3. FontsCollectorDialog
// ---------------------------------------------------------------------------

FontsCollectorDialog::FontsCollectorDialog(const core::AssDocument& doc, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("Fonts Collector"));
    resize(540, 380);

    auto* layout = new QVBoxLayout(this);

    std::map<std::string, std::set<std::string>> fontSources;
    for (const auto& st : doc.styles()) {
        if (!st.fontName.empty()) {
            fontSources[st.fontName].insert("Style: " + st.name);
        }
    }
    for (size_t i = 0; i < doc.eventCount(); ++i) {
        const auto& ev = doc.eventAt(i);
        for (const auto& fn : extractFnTags(ev.text)) {
            fontSources[fn].insert("\\fn tag");
        }
    }

    auto* summary = new QLabel(
        QStringLiteral("Found %1 required font famil%2 across styles and \\fn tags.")
            .arg(fontSources.size())
            .arg(fontSources.size() == 1 ? QStringLiteral("y") : QStringLiteral("ies")),
        this
    );
    layout->addWidget(summary);

    m_fontTree = new QTreeWidget(this);
    m_fontTree->setHeaderLabels({QStringLiteral("Font Family"), QStringLiteral("Used By"), QStringLiteral("System Status")});
    m_fontTree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_fontTree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_fontTree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);

    const QStringList systemFamilies = QFontDatabase::families();
    std::set<QString> sysLower;
    for (const QString& f : systemFamilies) {
        sysLower.insert(f.toLower());
    }

    for (const auto& [fontName, sources] : fontSources) {
        QStringList srcList;
        for (const auto& s : sources) {
            srcList.push_back(QString::fromStdString(s));
        }
        const QString qFont = QString::fromStdString(fontName);
        const bool installed = sysLower.contains(qFont.toLower());
        auto* item = new QTreeWidgetItem(m_fontTree, {
            qFont,
            srcList.join(QStringLiteral(", ")),
            installed ? QStringLiteral("Installed") : QStringLiteral("Missing")
        });
        Q_UNUSED(item);
    }
    layout->addWidget(m_fontTree, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

// ---------------------------------------------------------------------------
// 4. AttachmentsDialog
// ---------------------------------------------------------------------------

AttachmentsDialog::AttachmentsDialog(const core::AssDocument& doc, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("Attachments"));
    resize(540, 360);

    auto* layout = new QVBoxLayout(this);

    m_tree = new QTreeWidget(this);
    m_tree->setHeaderLabels({QStringLiteral("Section"), QStringLiteral("Name"), QStringLiteral("Encoded Lines")});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);

    size_t attachmentCount = 0;
    for (const auto& sec : doc.sections()) {
        QString hdr = QString::fromStdString(sec.header).trimmed();
        const QString hdrLower = hdr.toLower();
        if (hdrLower != QLatin1String("[fonts]") && hdrLower != QLatin1String("[graphics]")) {
            continue;
        }
        const std::vector<std::string>* linesPtr = sec.attachmentLines ? sec.attachmentLines.get() : nullptr;
        std::vector<std::string> fallbackLines;
        if (!linesPtr) {
            for (const auto& sl : sec.lines) {
                fallbackLines.push_back(sl.raw);
            }
            linesPtr = &fallbackLines;
        }

        QString currentName;
        size_t payloadLines = 0;
        auto flush = [&]() {
            if (!currentName.isEmpty()) {
                new QTreeWidgetItem(m_tree, {hdr, currentName, QString::number(payloadLines)});
                ++attachmentCount;
                currentName.clear();
                payloadLines = 0;
            }
        };

        for (const auto& rawLine : *linesPtr) {
            const QString line = QString::fromStdString(rawLine).trimmed();
            if (line.startsWith(QLatin1String("fontname:"), Qt::CaseInsensitive)) {
                flush();
                currentName = line.mid(9).trimmed();
            } else if (line.startsWith(QLatin1String("filename:"), Qt::CaseInsensitive)) {
                flush();
                currentName = line.mid(9).trimmed();
            } else if (!line.isEmpty() && !currentName.isEmpty()) {
                ++payloadLines;
            }
        }
        flush();
    }

    auto* summary = new QLabel(
        attachmentCount == 0
            ? QStringLiteral("No embedded [Fonts] or [Graphics] attachments found.")
            : QStringLiteral("%1 embedded attachment(s) found.").arg(attachmentCount),
        this
    );
    layout->addWidget(summary);
    layout->addWidget(m_tree, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

// ---------------------------------------------------------------------------
// 5. SourceViewDialog
// ---------------------------------------------------------------------------

SourceViewDialog::SourceViewDialog(const core::AssDocument& doc, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("ASS Source View"));
    resize(760, 520);

    auto* layout = new QVBoxLayout(this);

    m_editor = new QPlainTextEdit(this);
    m_editor->setReadOnly(true);
    m_editor->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_editor->setPlainText(QString::fromStdString(doc.serialize()));
    layout->addWidget(m_editor, 1);

    auto* btnRow = new QHBoxLayout();
    auto* copyBtn = new QPushButton(QStringLiteral("Copy All"), this);
    connect(copyBtn, &QPushButton::clicked, this, [this]() {
        if (auto* cb = QApplication::clipboard()) {
            cb->setText(m_editor->toPlainText());
        }
    });
    btnRow->addWidget(copyBtn);
    btnRow->addStretch();

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    btnRow->addWidget(buttons);
    layout->addLayout(btnRow);
}

// ---------------------------------------------------------------------------
// 6. StatisticsDialog
// ---------------------------------------------------------------------------

StatisticsDialog::StatisticsDialog(const core::AssDocument& doc, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("Script Statistics"));
    setMinimumWidth(380);

    size_t dialogueCount = 0;
    size_t commentCount = 0;
    int64_t totalDurMs = 0;
    size_t totalChars = 0;
    size_t totalWords = 0;
    double maxCps = 0.0;
    std::set<std::string> usedStyles;

    for (size_t i = 0; i < doc.eventCount(); ++i) {
        const auto& ev = doc.eventAt(i);
        usedStyles.insert(ev.style);
        if (ev.type == core::AssEventType::Dialogue) {
            ++dialogueCount;
            const int64_t dur = ev.durationMs();
            totalDurMs += dur;
            const std::string visible = ev.visibleText();
            totalChars += visible.size();
            totalWords += countWords(visible);
            if (dur > 0) {
                maxCps = std::max(maxCps, ev.charactersPerSecond());
            }
        } else if (ev.type == core::AssEventType::Comment) {
            ++commentCount;
        }
    }

    const double totalSec = static_cast<double>(totalDurMs) / 1000.0;
    const double avgCps = totalSec > 0.0 ? static_cast<double>(totalChars) / totalSec : 0.0;
    const double avgWpm = totalSec > 0.0 ? (static_cast<double>(totalWords) / totalSec) * 60.0 : 0.0;

    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout();
    form->addRow(QStringLiteral("Total Lines:"), new QLabel(QString::number(doc.eventCount()), this));
    form->addRow(QStringLiteral("Dialogue Lines:"), new QLabel(QString::number(dialogueCount), this));
    form->addRow(QStringLiteral("Comment Lines:"), new QLabel(QString::number(commentCount), this));
    form->addRow(QStringLiteral("Defined Styles:"), new QLabel(QString::number(doc.styles().size()), this));
    form->addRow(QStringLiteral("Used Styles:"), new QLabel(QString::number(usedStyles.size()), this));
    form->addRow(QStringLiteral("Total Dialogue Duration:"),
                 new QLabel(QString::fromStdString(core::AssTime(totalDurMs).toString()), this));
    form->addRow(QStringLiteral("Average CPS:"), new QLabel(QString::number(avgCps, 'f', 1), this));
    form->addRow(QStringLiteral("Peak CPS:"), new QLabel(QString::number(maxCps, 'f', 1), this));
    form->addRow(QStringLiteral("Average WPM:"), new QLabel(QString::number(avgWpm, 'f', 1), this));
    layout->addLayout(form);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

} // namespace aegicut::ui
