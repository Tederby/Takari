#include "ui/automation/QtAutomationHost.hpp"

#include "ui/panels/EffectControlsPanel.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFont>
#include <QFontMetricsF>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QThread>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace aegicut::ui {

namespace {

constexpr int kReFlagICase = 1 << 0;
constexpr int kReFlagNoSub = 1 << 1;
constexpr int kReFlagNoModM = 1 << 3;
constexpr int kReFlagModS = 1 << 4;

QRegularExpression::PatternOptions toQtRegexOptions(int flags) {
    QRegularExpression::PatternOptions opts = QRegularExpression::UseUnicodePropertiesOption;
    if ((flags & kReFlagICase) != 0) {
        opts |= QRegularExpression::CaseInsensitiveOption;
    }
    if ((flags & kReFlagNoModM) == 0) {
        opts |= QRegularExpression::MultilineOption;
    }
    if ((flags & kReFlagModS) != 0) {
        opts |= QRegularExpression::DotMatchesEverythingOption;
    }
    return opts;
}

QColor parseColorString(const QString& raw, QColor fallback = Qt::white) {
    const QString s = raw.trimmed();
    if (s.startsWith(QLatin1Char('#'))) {
        if (s.size() == 7) {
            const QColor c(s);
            if (c.isValid()) return c;
        } else if (s.size() == 9) {
            // Aegisub #RRGGBBAA
            bool okR = false, okG = false, okB = false, okA = false;
            const int r = s.mid(1, 2).toInt(&okR, 16);
            const int g = s.mid(3, 2).toInt(&okG, 16);
            const int b = s.mid(5, 2).toInt(&okB, 16);
            const int a = s.mid(7, 2).toInt(&okA, 16);
            if (okR && okG && okB && okA) {
                return QColor(r, g, b, a);
            }
        }
    }
    if (const auto assCol = core::AssColor::parse(s.toStdString())) {
        return QColor(assCol->r, assCol->g, assCol->b, 255 - assCol->a);
    }
    return fallback;
}

QString formatDialogColor(const QColor& col, bool includeAlpha) {
    if (includeAlpha) {
        return QStringLiteral("#%1%2%3%4")
            .arg(col.red(), 2, 16, QLatin1Char('0'))
            .arg(col.green(), 2, 16, QLatin1Char('0'))
            .arg(col.blue(), 2, 16, QLatin1Char('0'))
            .arg(col.alpha(), 2, 16, QLatin1Char('0'))
            .toUpper();
    }
    return QStringLiteral("#%1%2%3")
        .arg(col.red(), 2, 16, QLatin1Char('0'))
        .arg(col.green(), 2, 16, QLatin1Char('0'))
        .arg(col.blue(), 2, 16, QLatin1Char('0'))
        .toUpper();
}

int parseAlphaHex(const QString& raw) {
    QString s = raw.trimmed();
    if (s.startsWith(QLatin1Char('#'))) s = s.mid(1);
    else if (s.startsWith(QStringLiteral("&H"), Qt::CaseInsensitive)) s = s.mid(2);
    if (s.endsWith(QLatin1Char('&'))) s.chop(1);
    bool ok = false;
    const int val = s.left(2).toInt(&ok, 16);
    return ok ? std::clamp(val, 0, 255) : 0;
}

} // namespace

QtAutomationHost::QtAutomationHost(
    QWidget* uiParent,
    QtAutomationSnapshot snapshot,
    std::function<void(double, QString)> progressCallback,
    std::function<void(QString)> statusCallback
)
    : m_uiParent(uiParent),
      m_snapshot(std::move(snapshot)),
      m_progressCb(std::move(progressCallback)),
      m_statusCb(std::move(statusCallback)) {}

automation::TextExtents QtAutomationHost::measureTextExtentsOnGuiThread(
    const core::AssStyle& style,
    const QString& text
) const {
    QFont font(QString::fromStdString(style.fontName));
    const double fs = std::clamp(style.fontSize > 0.0 ? style.fontSize : 48.0, 4.0, 600.0);
    // ASS Fontsize corresponds closely to pixel height (ascent + descent) in libass/VSFilter
    font.setPixelSize(std::max(1, static_cast<int>(std::lround(fs))));
    font.setBold(style.bold);
    font.setItalic(style.italic);
    font.setUnderline(style.underline);
    font.setStrikeOut(style.strikeOut);
    if (std::abs(style.spacing) > 1e-4) {
        font.setLetterSpacing(QFont::AbsoluteSpacing, style.spacing);
    }

    const QFontMetricsF fm(font);
    const double sx = style.scaleX > 0.0 ? (style.scaleX / 100.0) : 1.0;
    const double sy = style.scaleY > 0.0 ? (style.scaleY / 100.0) : 1.0;

    // Normalize QFontMetricsF height ratio so measured metrics match ASS Fontsize cleanly across platforms
    const double rawHeight = std::max(1.0, fm.ascent() + fm.descent());
    const double normScale = fs / rawHeight;

    automation::TextExtents ext;
    ext.width = fm.horizontalAdvance(text) * normScale * sx;
    ext.height = (fm.ascent() + fm.descent()) * normScale * sy;
    ext.descent = fm.descent() * normScale * sy;
    ext.extLead = std::max(0.0, fm.leading()) * normScale * sy;
    return ext;
}

automation::TextExtents QtAutomationHost::measureTextExtents(
    const core::AssStyle& style,
    std::string_view text
) {
    // 1. Prefer thread-safe, pixel-accurate libass glyph shaping when not running in offscreen headless CI
    if (m_snapshot.libassMetrics && m_snapshot.libassMetrics->isAvailable() &&
        QGuiApplication::platformName() != QLatin1String("offscreen")) {
        if (const auto measured = m_snapshot.libassMetrics->measure(style, text)) {
            return automation::TextExtents{measured->width, measured->height, measured->descent, measured->extLead};
        }
    }

    // 2. Fallback: fast mutex-guarded QFontMetricsF cache (also used in headless offscreen CTest)
    std::string cacheKey;
    cacheKey.reserve(style.fontName.size() + text.size() + 48);
    cacheKey.append(style.fontName);
    cacheKey.push_back('|');
    cacheKey.append(std::to_string(static_cast<int>(std::lround(style.fontSize * 10.0))));
    cacheKey.push_back('|');
    cacheKey.push_back(style.bold ? '1' : '0');
    cacheKey.push_back(style.italic ? '1' : '0');
    cacheKey.push_back('|');
    cacheKey.append(std::to_string(static_cast<int>(std::lround(style.scaleX * 10.0))));
    cacheKey.push_back('|');
    cacheKey.append(std::to_string(static_cast<int>(std::lround(style.scaleY * 10.0))));
    cacheKey.push_back('|');
    cacheKey.append(std::to_string(static_cast<int>(std::lround(style.spacing * 10.0))));
    cacheKey.push_back('|');
    cacheKey.append(text);

    {
        std::lock_guard<std::mutex> lock(m_metricsMutex);
        if (const auto it = m_metricsCache.find(cacheKey); it != m_metricsCache.end()) {
            return it->second;
        }
    }

    const QString qText = QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
    automation::TextExtents res;

    if (!QCoreApplication::instance()) {
        res = automation::AutomationHost::measureTextExtents(style, text);
    } else if (!m_uiParent || QThread::currentThread() == m_uiParent->thread()) {
        res = measureTextExtentsOnGuiThread(style, qText);
    } else {
        QMetaObject::invokeMethod(
            m_uiParent.data(),
            [this, &style, &qText, &res]() {
                res = measureTextExtentsOnGuiThread(style, qText);
            },
            Qt::BlockingQueuedConnection
        );
    }

    {
        std::lock_guard<std::mutex> lock(m_metricsMutex);
        if (m_metricsCache.size() > 8192) {
            m_metricsCache.clear();
        }
        m_metricsCache.emplace(std::move(cacheKey), res);
    }
    return res;
}

automation::DialogResult QtAutomationHost::showDialogOnGuiThread(const automation::DialogSpec& spec) const {
    automation::DialogResult result;
    result.hasCustomButtons = !spec.buttons.empty();

    if (QGuiApplication::platformName() == QLatin1String("offscreen")) {
        // Never hang headless CTest with an interactive modal dialog; accept defaults cleanly
        result.accepted = true;
        if (!spec.buttons.empty()) {
            result.clickedButton = spec.buttons.front();
        }
        for (const auto& c : spec.controls) {
            if (c.name.empty()) continue;
            switch (c.kind) {
                case automation::DialogControlClass::IntEdit:
                    result.values[c.name] = static_cast<int64_t>(std::llround(c.numberValue));
                    break;
                case automation::DialogControlClass::FloatEdit:
                    result.values[c.name] = c.numberValue;
                    break;
                case automation::DialogControlClass::Checkbox:
                    result.values[c.name] = c.boolValue;
                    break;
                case automation::DialogControlClass::Label:
                    break;
                default:
                    result.values[c.name] = c.textValue;
                    break;
            }
        }
        return result;
    }

    QDialog dlg(m_uiParent.data());
    dlg.setWindowTitle(QString::fromStdString(spec.title.empty() ? "Lua Automation Dialog" : spec.title));
    dlg.setMinimumWidth(340);

    auto* root = new QVBoxLayout(&dlg);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    auto* grid = new QGridLayout();
    grid->setSpacing(6);

    struct BoundControl {
        std::string name;
        automation::DialogControlClass kind;
        QWidget* widget{nullptr};
        std::shared_ptr<QColor> colorState;
    };
    std::vector<BoundControl> bound;
    bound.reserve(spec.controls.size());

    for (const auto& c : spec.controls) {
        QWidget* w = nullptr;
        std::shared_ptr<QColor> colorState;

        switch (c.kind) {
            case automation::DialogControlClass::Label: {
                auto* lbl = new QLabel(QString::fromStdString(c.label), &dlg);
                w = lbl;
                break;
            }
            case automation::DialogControlClass::Edit: {
                auto* edit = new QLineEdit(QString::fromStdString(c.textValue), &dlg);
                w = edit;
                break;
            }
            case automation::DialogControlClass::IntEdit: {
                auto* spin = new QSpinBox(&dlg);
                const int lo = c.minValue ? static_cast<int>(std::lround(*c.minValue)) : -100000000;
                const int hi = c.maxValue ? static_cast<int>(std::lround(*c.maxValue)) : 100000000;
                spin->setRange(std::min(lo, hi), std::max(lo, hi));
                spin->setValue(static_cast<int>(std::lround(c.numberValue)));
                w = spin;
                break;
            }
            case automation::DialogControlClass::FloatEdit: {
                auto* spin = new QDoubleSpinBox(&dlg);
                const double lo = c.minValue.value_or(-1e7);
                const double hi = c.maxValue.value_or(1e7);
                spin->setRange(std::min(lo, hi), std::max(lo, hi));
                spin->setDecimals(3);
                spin->setSingleStep(c.stepValue.value_or(1.0));
                spin->setValue(c.numberValue);
                w = spin;
                break;
            }
            case automation::DialogControlClass::TextBox: {
                auto* tb = new QPlainTextEdit(QString::fromStdString(c.textValue), &dlg);
                tb->setMinimumHeight(68);
                w = tb;
                break;
            }
            case automation::DialogControlClass::Dropdown: {
                auto* combo = new QComboBox(&dlg);
                for (const auto& it : c.items) {
                    combo->addItem(QString::fromStdString(it));
                }
                const int idx = combo->findText(QString::fromStdString(c.textValue));
                if (idx >= 0) combo->setCurrentIndex(idx);
                w = combo;
                break;
            }
            case automation::DialogControlClass::Checkbox: {
                auto* cb = new QCheckBox(QString::fromStdString(c.label), &dlg);
                cb->setChecked(c.boolValue);
                w = cb;
                break;
            }
            case automation::DialogControlClass::Color:
            case automation::DialogControlClass::ColorAlpha: {
                const bool withAlpha = (c.kind == automation::DialogControlClass::ColorAlpha);
                colorState = std::make_shared<QColor>(parseColorString(QString::fromStdString(c.textValue)));
                auto* btn = new ColorSwatchButton(formatDialogColor(*colorState, withAlpha), &dlg);
                btn->setSwatchColor(*colorState);
                QObject::connect(btn, &QPushButton::clicked, &dlg, [btn, colorState, withAlpha, &dlg]() {
                    QColorDialog::ColorDialogOptions opts = withAlpha
                        ? QColorDialog::ShowAlphaChannel
                        : QColorDialog::ColorDialogOptions{};
                    const QColor picked = QColorDialog::getColor(*colorState, &dlg, QStringLiteral("Pick Color"), opts);
                    if (picked.isValid()) {
                        *colorState = picked;
                        btn->setSwatchColor(picked);
                    }
                });
                w = btn;
                break;
            }
            case automation::DialogControlClass::Alpha: {
                auto* spin = new QSpinBox(&dlg);
                spin->setRange(0, 255);
                spin->setValue(parseAlphaHex(QString::fromStdString(c.textValue)));
                spin->setPrefix(QStringLiteral("Alpha: "));
                w = spin;
                break;
            }
        }

        if (w) {
            if (!c.hint.empty()) {
                w->setToolTip(QString::fromStdString(c.hint));
            }
            grid->addWidget(w, c.y, c.x, std::max(1, c.height), std::max(1, c.width));
            if (c.kind != automation::DialogControlClass::Label && !c.name.empty()) {
                bound.push_back(BoundControl{c.name, c.kind, w, colorState});
            }
        }
    }
    root->addLayout(grid);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();

    if (spec.buttons.empty()) {
        auto* okBtn = new QPushButton(QStringLiteral("OK"), &dlg);
        auto* cancelBtn = new QPushButton(QStringLiteral("Cancel"), &dlg);
        okBtn->setDefault(true);
        QObject::connect(okBtn, &QPushButton::clicked, &dlg, [&]() {
            result.accepted = true;
            dlg.accept();
        });
        QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
        btnRow->addWidget(okBtn);
        btnRow->addWidget(cancelBtn);
    } else {
        std::string cancelLabel;
        if (const auto it = spec.buttonIds.find("cancel"); it != spec.buttonIds.end()) {
            cancelLabel = it->second;
        }
        std::string okLabel;
        if (const auto it = spec.buttonIds.find("ok"); it != spec.buttonIds.end()) {
            okLabel = it->second;
        }
        for (size_t i = 0; i < spec.buttons.size(); ++i) {
            const std::string& label = spec.buttons[i];
            auto* b = new QPushButton(QString::fromStdString(label), &dlg);
            if (label == okLabel || (okLabel.empty() && i == 0)) {
                b->setDefault(true);
            }
            QObject::connect(b, &QPushButton::clicked, &dlg, [&, label, cancelLabel]() {
                if (!cancelLabel.empty() && label == cancelLabel) {
                    result.accepted = false;
                    dlg.reject();
                } else {
                    result.accepted = true;
                    result.clickedButton = label;
                    dlg.accept();
                }
            });
            btnRow->addWidget(b);
        }
    }
    root->addLayout(btnRow);

    dlg.exec();

    // Always harvest current values into result table (matching Aegisub spec)
    for (const auto& b : bound) {
        switch (b.kind) {
            case automation::DialogControlClass::Edit:
                result.values[b.name] = static_cast<QLineEdit*>(b.widget)->text().toStdString();
                break;
            case automation::DialogControlClass::IntEdit:
                result.values[b.name] = static_cast<int64_t>(static_cast<QSpinBox*>(b.widget)->value());
                break;
            case automation::DialogControlClass::FloatEdit:
                result.values[b.name] = static_cast<QDoubleSpinBox*>(b.widget)->value();
                break;
            case automation::DialogControlClass::TextBox:
                result.values[b.name] = static_cast<QPlainTextEdit*>(b.widget)->toPlainText().toStdString();
                break;
            case automation::DialogControlClass::Dropdown:
                result.values[b.name] = static_cast<QComboBox*>(b.widget)->currentText().toStdString();
                break;
            case automation::DialogControlClass::Checkbox:
                result.values[b.name] = static_cast<QCheckBox*>(b.widget)->isChecked();
                break;
            case automation::DialogControlClass::Color:
                result.values[b.name] = formatDialogColor(b.colorState ? *b.colorState : QColor(Qt::white), false).toStdString();
                break;
            case automation::DialogControlClass::ColorAlpha:
                result.values[b.name] = formatDialogColor(b.colorState ? *b.colorState : QColor(Qt::white), true).toStdString();
                break;
            case automation::DialogControlClass::Alpha: {
                const int a = static_cast<QSpinBox*>(b.widget)->value();
                result.values[b.name] = QStringLiteral("#%1").arg(a, 2, 16, QLatin1Char('0')).toUpper().toStdString();
                break;
            }
            case automation::DialogControlClass::Label:
                break;
        }
    }

    return result;
}

automation::DialogResult QtAutomationHost::showDialog(const automation::DialogSpec& spec) {
    if (!QCoreApplication::instance() || !m_uiParent) {
        return automation::AutomationHost::showDialog(spec);
    }
    if (QThread::currentThread() == m_uiParent->thread()) {
        return showDialogOnGuiThread(spec);
    }
    automation::DialogResult res;
    QMetaObject::invokeMethod(
        m_uiParent.data(),
        [this, &spec, &res]() {
            res = showDialogOnGuiThread(spec);
        },
        Qt::BlockingQueuedConnection
    );
    return res;
}

std::optional<int64_t> QtAutomationHost::frameFromMs(int64_t ms) {
    if (m_snapshot.frameIndex.frameCount() > 0) {
        return static_cast<int64_t>(m_snapshot.frameIndex.frameIndexForTimeMs(ms));
    }
    if (m_snapshot.hasMedia && m_snapshot.fps > 0.0) {
        return static_cast<int64_t>(std::floor(static_cast<double>(std::max<int64_t>(0, ms)) * m_snapshot.fps / 1000.0));
    }
    return std::nullopt;
}

std::optional<int64_t> QtAutomationHost::msFromFrame(int64_t frame) {
    if (frame < 0) return std::nullopt;
    if (m_snapshot.frameIndex.frameCount() > 0) {
        return m_snapshot.frameIndex.timeMsForFrame(static_cast<size_t>(frame));
    }
    if (m_snapshot.hasMedia && m_snapshot.fps > 0.0) {
        return static_cast<int64_t>(std::llround(static_cast<double>(frame) * 1000.0 / m_snapshot.fps));
    }
    return std::nullopt;
}

std::optional<automation::VideoInfo> QtAutomationHost::videoSize() {
    if (!m_snapshot.hasMedia || m_snapshot.videoWidth <= 0 || m_snapshot.videoHeight <= 0) {
        return std::nullopt;
    }
    automation::VideoInfo info;
    info.width = m_snapshot.videoWidth;
    info.height = m_snapshot.videoHeight;
    info.aspectRatio = static_cast<double>(info.width) / static_cast<double>(info.height);
    info.fps = m_snapshot.fps;
    return info;
}

std::vector<int64_t> QtAutomationHost::keyframes() {
    if (m_snapshot.frameIndex.frameCount() > 0) {
        std::vector<int64_t> kfFrames;
        kfFrames.reserve(m_snapshot.keyframesMs.size());
        for (const int64_t ms : m_snapshot.keyframesMs) {
            kfFrames.push_back(static_cast<int64_t>(m_snapshot.frameIndex.frameIndexForTimeMs(ms)));
        }
        return kfFrames;
    }
    if (m_snapshot.hasMedia && m_snapshot.fps > 0.0) {
        std::vector<int64_t> kfFrames;
        kfFrames.reserve(m_snapshot.keyframesMs.size());
        for (const int64_t ms : m_snapshot.keyframesMs) {
            kfFrames.push_back(static_cast<int64_t>(
                std::floor(static_cast<double>(std::max<int64_t>(0, ms)) * m_snapshot.fps / 1000.0)
            ));
        }
        return kfFrames;
    }
    return {};
}

automation::ProjectProperties QtAutomationHost::projectProperties() {
    return m_snapshot.projectProps;
}

std::optional<automation::AudioSelection> QtAutomationHost::audioSelection() {
    return m_snapshot.audioSelection;
}

const automation::AudioFeaturesSnapshot* QtAutomationHost::audioFeatures() const {
    return m_snapshot.audioFeatures.get();
}

std::string QtAutomationHost::fileName() {
    return m_snapshot.fileName;
}

std::string QtAutomationHost::decodePath(std::string_view path) {
    QString s = QString::fromUtf8(path.data(), static_cast<qsizetype>(path.size()));
    s.replace(QStringLiteral("?script"), QString::fromStdString(m_snapshot.scriptDirPath));
    s.replace(QStringLiteral("?user"), QString::fromStdString(m_snapshot.userDataDirPath));
    s.replace(QStringLiteral("?data"), QString::fromStdString(m_snapshot.userDataDirPath));
    return s.toStdString();
}

std::string QtAutomationHost::clipboardGet() {
    if (!QGuiApplication::instance()) return {};
    std::string out;
    auto readClip = [&]() {
        if (auto* cb = QGuiApplication::clipboard()) {
            out = cb->text().toStdString();
        }
    };
    if (!m_uiParent || QThread::currentThread() == m_uiParent->thread()) {
        readClip();
    } else {
        QMetaObject::invokeMethod(m_uiParent.data(), readClip, Qt::BlockingQueuedConnection);
    }
    return out;
}

bool QtAutomationHost::clipboardSet(std::string_view text) {
    if (!QGuiApplication::instance()) return false;
    const QString qText = QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
    bool ok = false;
    auto writeClip = [&]() {
        if (auto* cb = QGuiApplication::clipboard()) {
            cb->setText(qText);
            ok = true;
        }
    };
    if (!m_uiParent || QThread::currentThread() == m_uiParent->thread()) {
        writeClip();
    } else {
        QMetaObject::invokeMethod(m_uiParent.data(), writeClip, Qt::BlockingQueuedConnection);
    }
    return ok;
}

void QtAutomationHost::progressSet(double percent) {
    m_lastProgressPct = std::clamp(percent, 0.0, 100.0);
    if (m_progressCb) {
        m_progressCb(m_lastProgressPct, m_lastProgressTask);
    }
}

void QtAutomationHost::progressTask(std::string_view task) {
    m_lastProgressTask = QString::fromUtf8(task.data(), static_cast<qsizetype>(task.size()));
    if (m_progressCb) {
        m_progressCb(m_lastProgressPct, m_lastProgressTask);
    }
}

void QtAutomationHost::progressTitle(std::string_view title) {
    m_lastProgressTask = QString::fromUtf8(title.data(), static_cast<qsizetype>(title.size()));
    if (m_progressCb) {
        m_progressCb(m_lastProgressPct, m_lastProgressTask);
    }
}

void QtAutomationHost::setStatusText(std::string_view text) {
    if (m_statusCb) {
        m_statusCb(QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())));
    }
}

std::optional<automation::RegexMatchResult> QtAutomationHost::regexMatch(
    std::string_view pattern,
    std::string_view subject,
    int flags,
    size_t startByteOffset
) {
    if (startByteOffset > subject.size()) {
        return automation::RegexMatchResult{};
    }
    const QRegularExpression re(
        QString::fromUtf8(pattern.data(), static_cast<qsizetype>(pattern.size())),
        toQtRegexOptions(flags)
    );
    if (!re.isValid()) {
        return automation::RegexMatchResult{};
    }

    const QString full = QString::fromUtf8(subject.data(), static_cast<qsizetype>(subject.size()));
    const QString prefix = QString::fromUtf8(subject.data(), static_cast<qsizetype>(startByteOffset));
    const qsizetype startCharIdx = prefix.size();

    const QRegularExpressionMatch match = re.match(full, startCharIdx);
    automation::RegexMatchResult out;
    if (!match.hasMatch()) {
        return out;
    }

    out.matched = true;
    const int lastGroup = ((flags & kReFlagNoSub) != 0) ? 0 : match.lastCapturedIndex();
    out.groups.reserve(static_cast<size_t>(std::max(0, lastGroup)) + 1u);
    for (int g = 0; g <= lastGroup; ++g) {
        automation::RegexCapture cap;
        const qsizetype cStart = match.capturedStart(g);
        const qsizetype cLen = match.capturedLength(g);
        if (cStart >= 0) {
            const qsizetype bStart = full.left(cStart).toUtf8().size();
            const QByteArray capUtf8 = match.captured(g).toUtf8();
            cap.first = static_cast<int64_t>(bStart + 1);
            cap.last = static_cast<int64_t>(bStart + capUtf8.size());
            cap.text.assign(capUtf8.constData(), static_cast<size_t>(capUtf8.size()));
            (void)cLen;
        }
        out.groups.push_back(std::move(cap));
    }
    return out;
}

std::optional<std::pair<std::string, int>> QtAutomationHost::regexReplace(
    std::string_view pattern,
    std::string_view replacement,
    std::string_view subject,
    int flags,
    int maxCount
) {
    const QRegularExpression re(
        QString::fromUtf8(pattern.data(), static_cast<qsizetype>(pattern.size())),
        toQtRegexOptions(flags)
    );
    if (!re.isValid()) {
        return std::make_pair(std::string(subject), 0);
    }

    const QString subj = QString::fromUtf8(subject.data(), static_cast<qsizetype>(subject.size()));
    const QString rep = QString::fromUtf8(replacement.data(), static_cast<qsizetype>(replacement.size()));

    QString out;
    qsizetype pos = 0;
    int count = 0;
    auto it = re.globalMatch(subj);
    while (it.hasNext()) {
        if (maxCount > 0 && count >= maxCount) {
            break;
        }
        const QRegularExpressionMatch m = it.next();
        out.append(subj.mid(pos, m.capturedStart(0) - pos));

        // Expand \0..\9 and & backreferences (Aegisub regex syntax)
        for (qsizetype i = 0; i < rep.size(); ++i) {
            if (rep[i] == QLatin1Char('\\') && i + 1 < rep.size()) {
                const QChar next = rep[i + 1];
                if (next >= QLatin1Char('0') && next <= QLatin1Char('9')) {
                    const int idx = next.unicode() - '0';
                    if (idx <= m.lastCapturedIndex()) {
                        out.append(m.captured(idx));
                    }
                    ++i;
                    continue;
                }
                if (next == QLatin1Char('\\') || next == QLatin1Char('&')) {
                    out.append(next);
                    ++i;
                    continue;
                }
            } else if (rep[i] == QLatin1Char('&')) {
                out.append(m.captured(0));
                continue;
            }
            out.append(rep[i]);
        }

        pos = m.capturedEnd(0);
        ++count;
    }
    out.append(subj.mid(pos));
    return std::make_pair(out.toStdString(), count);
}

std::optional<std::string> QtAutomationHost::unicodeToUpper(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())).toUpper().toStdString();
}

std::optional<std::string> QtAutomationHost::unicodeToLower(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size())).toLower().toStdString();
}

} // namespace aegicut::ui
