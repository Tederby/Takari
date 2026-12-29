#include "ui/app/MainWindow.hpp"

#include "core/QcAnalyzer.hpp"
#include "core/TimingProcessor.hpp"
#include "ui/dialogs/LuaScriptsDialog.hpp"
#include "ui/dialogs/ScriptPropertiesDialog.hpp"
#include "ui/dialogs/StyleManagerDialog.hpp"
#include "ui/models/UndoCommands.hpp"

#include <QRegularExpression>
#include <QStatusBar>

#include <algorithm>
#include <set>

namespace aegicut::ui {

void MainWindow::openStyleManagerDialog() {
    StyleManagerDialog dlg(m_model->document(), this);
    if (dlg.exec() == QDialog::Accepted && dlg.hasChanges()) {
        core::AssDocument before = m_model->document();
        core::AssDocument after = dlg.resultDocument();
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model, std::move(before), std::move(after), QStringLiteral("Edit Script Styles")
        ));
        if (m_effectControls) m_effectControls->refreshStyleOptions();
        if (m_gridPanel) m_gridPanel->refreshStyleOptions();
        statusBar()->showMessage(QStringLiteral("Updated [V4+ Styles]"), 2500);
    }
}

void MainWindow::openTimingToolsDialog(TimingToolsDialog::ModeTab initialTab) {
    const auto sel = selectedRows();
    TimingToolsDialog dlg(initialTab, sel.size(), m_keyframeTimesMs.size(), this);
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }

    std::vector<size_t> selIndices;
    selIndices.reserve(sel.size());
    for (const int r : sel) {
        if (r >= 0) selIndices.push_back(static_cast<size_t>(r));
    }

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;

    if (dlg.activeTab() == TimingToolsDialog::ModeTab::ShiftTimes) {
        auto opt = dlg.shiftOptions();
        opt.selectedRows = selIndices;
        const core::FrameTimeIndex* fIdx = (m_programMonitor && m_programMonitor->videoWidget())
                                               ? &m_programMonitor->videoWidget()->frameTimeIndex()
                                               : nullptr;
        const auto res = core::applyShiftTimes(after, opt, fIdx);
        if (res.modifiedLines == 0) {
            statusBar()->showMessage(QStringLiteral("Shift Times: no lines modified"), 2000);
            return;
        }
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model, std::move(before), std::move(after),
            QStringLiteral("Shift Times (%1 lines)").arg(res.modifiedLines)
        ));
        statusBar()->showMessage(QStringLiteral("Shifted timing on %1 line(s)").arg(res.modifiedLines), 3000);
    } else {
        auto opt = dlg.postProcessOptions();
        opt.selectedRows = selIndices;
        const auto res = core::applyTimingPostProcess(after, opt, m_keyframeTimesMs);
        if (res.modifiedLines == 0) {
            statusBar()->showMessage(QStringLiteral("Timing Post-Processor: no adjustments needed"), 2500);
            return;
        }
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model, std::move(before), std::move(after),
            QStringLiteral("Timing Post-Processor (%1 lines)").arg(res.modifiedLines)
        ));
        statusBar()->showMessage(
            QStringLiteral("Timing Polish: %1 lines modified (%2 gaps closed, %3 KF snapped)")
                .arg(res.modifiedLines)
                .arg(res.gapsClosed)
                .arg(res.keyframesSnapped),
            4500
        );
    }
}

void MainWindow::openFindReplaceDialog() {
    if (!m_findReplaceDialog) {
        m_findReplaceDialog = new FindReplaceDialog(this);
        connect(m_findReplaceDialog, &FindReplaceDialog::findNextRequested, this, &MainWindow::handleFindNext);
        connect(m_findReplaceDialog, &FindReplaceDialog::replaceCurrentRequested, this, &MainWindow::handleReplaceCurrent);
        connect(m_findReplaceDialog, &FindReplaceDialog::replaceAllRequested, this, &MainWindow::handleReplaceAll);
    }
    m_findReplaceDialog->show();
    m_findReplaceDialog->raise();
    m_findReplaceDialog->activateWindow();
}

void MainWindow::handleFindNext(const FindReplaceRequest& req) {
    if (req.findText.isEmpty() || !m_model || m_model->rowCount() == 0) {
        return;
    }
    const int n = m_model->rowCount();
    const int startRow = (currentGridSourceRow() + 1) % n;
    const auto cs = req.matchCase ? Qt::CaseSensitive : Qt::CaseInsensitive;
    QRegularExpression regex;
    if (req.useRegex) {
        regex = QRegularExpression(req.findText, req.matchCase ? QRegularExpression::NoPatternOption : QRegularExpression::CaseInsensitiveOption);
        if (!regex.isValid()) {
            if (m_findReplaceDialog) m_findReplaceDialog->setStatusMessage(QStringLiteral("Invalid regex pattern"));
            return;
        }
    }

    auto readField = [&](const core::AssEvent& ev) -> QString {
        switch (req.field) {
            case FindField::Actor:  return QString::fromStdString(ev.actor);
            case FindField::Style:  return QString::fromStdString(ev.style);
            case FindField::Effect: return QString::fromStdString(ev.effect);
            case FindField::Text:
            default:                return QString::fromStdString(ev.text);
        }
    };

    for (int offset = 0; offset < n; ++offset) {
        const int r = (startRow + offset) % n;
        const auto* ev = m_model->eventAt(r);
        if (!ev) continue;
        const QString hay = readField(*ev);
        const bool matched = req.useRegex ? regex.match(hay).hasMatch() : hay.contains(req.findText, cs);
        if (matched) {
            selectRow(r);
            if (m_timeline) m_timeline->ensureTimeVisible(ev->start.milliseconds());
            if (m_findReplaceDialog) {
                m_findReplaceDialog->setStatusMessage(QStringLiteral("Matched on line #%1").arg(r + 1));
            }
            return;
        }
    }
    if (m_findReplaceDialog) m_findReplaceDialog->setStatusMessage(QStringLiteral("No match found"));
}

void MainWindow::handleReplaceCurrent(const FindReplaceRequest& req) {
    const int row = currentGridSourceRow();
    const auto* cur = m_model ? m_model->eventAt(row) : nullptr;
    if (!cur || req.findText.isEmpty()) {
        return;
    }
    const auto cs = req.matchCase ? Qt::CaseSensitive : Qt::CaseInsensitive;
    auto applyToStr = [&](QString s) -> QString {
        if (req.useRegex) {
            QRegularExpression re(req.findText, req.matchCase ? QRegularExpression::NoPatternOption : QRegularExpression::CaseInsensitiveOption);
            return re.isValid() ? s.replace(re, req.replaceText) : s;
        }
        return s.replace(req.findText, req.replaceText, cs);
    };

    core::AssEvent updated = *cur;
    switch (req.field) {
        case FindField::Actor:  updated.actor = applyToStr(QString::fromStdString(cur->actor)).toStdString(); break;
        case FindField::Style:  updated.style = applyToStr(QString::fromStdString(cur->style)).toStdString(); break;
        case FindField::Effect: updated.effect = applyToStr(QString::fromStdString(cur->effect)).toStdString(); break;
        case FindField::Text:
        default:                updated.text = applyToStr(QString::fromStdString(cur->text)).toStdString(); break;
    }
    if (updated.text != cur->text || updated.actor != cur->actor || updated.style != cur->style || updated.effect != cur->effect) {
        m_undoStack->push(new EditEventCommand(m_model, row, *cur, updated, QStringLiteral("Replace")));
    }
    handleFindNext(req);
}

void MainWindow::handleReplaceAll(const FindReplaceRequest& req) {
    if (req.findText.isEmpty() || !m_model || m_model->rowCount() == 0) {
        return;
    }
    const auto cs = req.matchCase ? Qt::CaseSensitive : Qt::CaseInsensitive;
    QRegularExpression regex;
    if (req.useRegex) {
        regex = QRegularExpression(req.findText, req.matchCase ? QRegularExpression::NoPatternOption : QRegularExpression::CaseInsensitiveOption);
        if (!regex.isValid()) {
            if (m_findReplaceDialog) m_findReplaceDialog->setStatusMessage(QStringLiteral("Invalid regex pattern"));
            return;
        }
    }

    const auto selVec = selectedRows();
    std::set<int> selSet(selVec.begin(), selVec.end());

    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    size_t replacedRows = 0;

    for (size_t i = 0; i < after.eventCount(); ++i) {
        if (req.selectedOnly && !selSet.contains(static_cast<int>(i))) {
            continue;
        }
        core::AssEvent ev = after.eventAt(i);
        auto replaceIn = [&](std::string& field) -> bool {
            QString s = QString::fromStdString(field);
            QString next = req.useRegex ? QString(s).replace(regex, req.replaceText)
                                        : QString(s).replace(req.findText, req.replaceText, cs);
            if (next != s) {
                field = next.toStdString();
                return true;
            }
            return false;
        };
        bool hit = false;
        switch (req.field) {
            case FindField::Actor:  hit = replaceIn(ev.actor); break;
            case FindField::Style:  hit = replaceIn(ev.style); break;
            case FindField::Effect: hit = replaceIn(ev.effect); break;
            case FindField::Text:
            default:                hit = replaceIn(ev.text); break;
        }
        if (hit) {
            after.setEvent(i, std::move(ev));
            ++replacedRows;
        }
    }

    if (replacedRows > 0) {
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model, std::move(before), std::move(after),
            QStringLiteral("Replace All (%1 lines)").arg(replacedRows)
        ));
    }
    if (m_findReplaceDialog) {
        m_findReplaceDialog->setStatusMessage(QStringLiteral("Replaced in %1 line(s)").arg(replacedRows));
    }
}

void MainWindow::openScriptPropertiesDialog() {
    ScriptPropertiesDialog dlg(m_model->document(), m_lastVideoWidth, m_lastVideoHeight, this);
    if (dlg.exec() == QDialog::Accepted && dlg.hasChanges()) {
        core::AssDocument before = m_model->document();
        core::AssDocument after = dlg.resultDocument();
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model, std::move(before), std::move(after), QStringLiteral("Script Properties / Resample")
        ));
        syncScriptResolutionToOverlay();
        statusBar()->showMessage(QStringLiteral("Updated Script Properties & Resolution"), 3000);
    }
}

void MainWindow::openLuaScriptsDialog() {
    const auto sel = selectedRows();
    std::vector<size_t> selIndices;
    selIndices.reserve(sel.size());
    for (const int r : sel) {
        if (r >= 0) selIndices.push_back(static_cast<size_t>(r));
    }
    LuaScriptsDialog dlg(m_model->document(), std::move(selIndices), currentGridSourceRow(), this);
    if (dlg.exec() == QDialog::Accepted && dlg.hasChanges()) {
        core::AssDocument before = m_model->document();
        core::AssDocument after = dlg.resultDocument();
        m_undoStack->push(new DocumentSnapshotCommand(
            m_model, std::move(before), std::move(after), dlg.undoDescription()
        ));
        if (m_effectControls) m_effectControls->refreshStyleOptions();
        if (m_gridPanel) m_gridPanel->refreshStyleOptions();
        if (m_rawAssEditor) m_rawAssEditor->refreshStyleOptions();
        statusBar()->showMessage(QStringLiteral("Applied %1").arg(dlg.undoDescription()), 3500);
    }
}

void MainWindow::runSafeQcCleanups() {
    core::AssDocument before = m_model->document();
    core::AssDocument after = before;
    const auto res = core::applySafeQcCleanups(after, false);
    if (!res.anyChanged()) {
        statusBar()->showMessage(QStringLiteral("QC Auto-Clean: script already clean"), 2000);
        return;
    }
    m_undoStack->push(new DocumentSnapshotCommand(
        m_model, std::move(before), std::move(after), QStringLiteral("QC Auto-Clean")
    ));
    if (m_qcPanel) m_qcPanel->refreshAudit();
    if (m_exportPanel) m_exportPanel->refreshSummary();
    statusBar()->showMessage(
        QStringLiteral("QC Auto-Clean: trimmed %1 outer space(s), fixed %2 invalid duration(s)")
            .arg(res.trimmedSpaces)
            .arg(res.fixedDurations),
        3500
    );
}

} // namespace aegicut::ui
