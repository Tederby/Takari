#include "ui/MainWindow.hpp"

#include "ui/UndoCommands.hpp"

#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QMenuBar>
#include <QMessageBox>
#include <QStatusBar>
#include <QToolBar>

static void initAegiCutQtResources() {
    Q_INIT_RESOURCE(resources);
}

namespace aegicut::ui {

void initUiResources() {
    static const bool initialized = []() {
        initAegiCutQtResources();
        return true;
    }();
    (void)initialized;
}

QString loadPremiereDarkStyleSheet() {
    initUiResources();
    QFile qssFile(QStringLiteral(":/themes/premiere_dark.qss"));
    if (qssFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString::fromUtf8(qssFile.readAll());
    }
    return {};
}

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent) {
    initUiResources();
    setDockNestingEnabled(true);
    resize(1440, 900);

    m_model = new SubtitleTableModel(this);
    m_undoStack = new QUndoStack(this);

    setupDockWorkspace();
    setupMenusAndToolbar();
    resetPremiereLayout();

    connect(m_undoStack, &QUndoStack::cleanChanged, this, [this](bool) {
        updateWindowTitle();
    });
    connect(m_model, &SubtitleTableModel::eventModified, this, [this](int row) {
        if (m_subtitleGrid && m_subtitleGrid->currentIndex().row() == row) {
            if (const auto* ev = m_model->eventAt(row)) {
                m_programMonitor->setPreviewSubtitleText(QString::fromStdString(ev->visibleText()));
                m_programMonitor->setTimecode(QString::fromStdString(ev->start.toString()));
            }
        }
    });

    selectRow(0);
    updateWindowTitle();
    statusBar()->showMessage(QStringLiteral("AegiCut Ready | Phase 1 Core & Workspace"));
}

MainWindow::~MainWindow() {
    if (m_undoStack) {
        m_undoStack->disconnect(this);
    }
    if (m_model) {
        m_model->disconnect(this);
    }
    if (m_subtitleGrid && m_subtitleGrid->selectionModel()) {
        m_subtitleGrid->selectionModel()->disconnect(this);
    }
}

void MainWindow::setupDockWorkspace() {
    // Central: Program Monitor
    m_programMonitor = new ProgramMonitorPanel(this);
    setCentralWidget(m_programMonitor);

    // Left: Effect Controls (Inspector)
    m_effectControls = new EffectControlsPanel(m_model, m_undoStack, this);
    m_effectDock = new QDockWidget(QStringLiteral("Effect Controls"), this);
    m_effectDock->setObjectName(QStringLiteral("EffectControlsDock"));
    m_effectDock->setWidget(m_effectControls);
    m_effectDock->setMinimumWidth(290);

    // Right / Center-Lower: Subtitle Grid (virtualized QTableView)
    m_subtitleGrid = new QTableView(this);
    m_subtitleGrid->setModel(m_model);
    m_subtitleGrid->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_subtitleGrid->setSelectionMode(QAbstractItemView::SingleSelection);
    m_subtitleGrid->setAlternatingRowColors(true);
    m_subtitleGrid->verticalHeader()->setVisible(false);
    m_subtitleGrid->verticalHeader()->setDefaultSectionSize(22);
    m_subtitleGrid->horizontalHeader()->setStretchLastSection(true);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColIndex, 44);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColLayer, 32);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColStart, 88);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColEnd, 88);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColDuration, 56);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColStyle, 90);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColActor, 80);
    m_subtitleGrid->setColumnWidth(SubtitleTableModel::ColCps, 48);

    m_gridDock = new QDockWidget(QStringLiteral("Subtitle Grid"), this);
    m_gridDock->setObjectName(QStringLiteral("SubtitleGridDock"));
    m_gridDock->setWidget(m_subtitleGrid);

    // Raw ASS Editor
    m_rawAssEditor = new RawAssEditorPanel(m_model, m_undoStack, this);
    m_rawEditorDock = new QDockWidget(QStringLiteral("Raw ASS Editor"), this);
    m_rawEditorDock->setObjectName(QStringLiteral("RawAssEditorDock"));
    m_rawEditorDock->setWidget(m_rawAssEditor);

    // Bottom: Multi-Track NLE Timeline
    m_timeline = new TimelinePanel(m_model, this);
    m_timelineDock = new QDockWidget(QStringLiteral("Timeline"), this);
    m_timelineDock->setObjectName(QStringLiteral("TimelineDock"));
    m_timelineDock->setWidget(m_timeline);

    connect(m_subtitleGrid->selectionModel(), &QItemSelectionModel::currentRowChanged,
            this, [this](const QModelIndex& current, const QModelIndex&) {
                onActiveRowChanged(current.isValid() ? current.row() : -1);
            });
}

void MainWindow::resetPremiereLayout() {
    addDockWidget(Qt::LeftDockWidgetArea, m_effectDock);
    addDockWidget(Qt::RightDockWidgetArea, m_gridDock);
    addDockWidget(Qt::RightDockWidgetArea, m_rawEditorDock);
    addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);

    splitDockWidget(m_rawEditorDock, m_gridDock, Qt::Vertical);

    m_effectDock->show();
    m_gridDock->show();
    m_rawEditorDock->show();
    m_timelineDock->show();
}

void MainWindow::setupMenusAndToolbar() {
    auto* fileMenu = menuBar()->addMenu(QStringLiteral("&File"));
    auto* newAct = fileMenu->addAction(QStringLiteral("&New Script"), QKeySequence::New, this, &MainWindow::newDocument);
    auto* openAct = fileMenu->addAction(QStringLiteral("&Open .ass/.ssa..."), QKeySequence::Open, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this,
            QStringLiteral("Open Subtitle Script"),
            QString(),
            QStringLiteral("ASS/SSA Subtitles (*.ass *.ssa);;All Files (*)")
        );
        if (!path.isEmpty() && !openFile(path)) {
            QMessageBox::warning(this, QStringLiteral("Open Failed"), QStringLiteral("Could not open subtitle file."));
        }
    });
    auto* saveAct = fileMenu->addAction(QStringLiteral("&Save"), QKeySequence::Save, this, [this]() {
        if (m_currentFilePath.isEmpty()) {
            const QString path = QFileDialog::getSaveFileName(
                this,
                QStringLiteral("Save Subtitle Script"),
                QStringLiteral("untitled.ass"),
                QStringLiteral("ASS Subtitle (*.ass);;SSA Subtitle (*.ssa)")
            );
            if (!path.isEmpty()) {
                saveFile(path);
            }
        } else {
            saveFile(m_currentFilePath);
        }
    });
    fileMenu->addAction(QStringLiteral("Save &As..."), QKeySequence::SaveAs, this, [this]() {
        const QString path = QFileDialog::getSaveFileName(
            this,
            QStringLiteral("Save Subtitle Script As"),
            m_currentFilePath.isEmpty() ? QStringLiteral("untitled.ass") : m_currentFilePath,
            QStringLiteral("ASS Subtitle (*.ass);;SSA Subtitle (*.ssa)")
        );
        if (!path.isEmpty()) {
            saveFile(path);
        }
    });
    fileMenu->addSeparator();
    fileMenu->addAction(QStringLiteral("E&xit"), QKeySequence::Quit, this, &QWidget::close);

    auto* editMenu = menuBar()->addMenu(QStringLiteral("&Edit"));
    auto* undoAct = m_undoStack->createUndoAction(this, QStringLiteral("&Undo"));
    undoAct->setShortcut(QKeySequence::Undo);
    auto* redoAct = m_undoStack->createRedoAction(this, QStringLiteral("&Redo"));
    redoAct->setShortcuts({QKeySequence::Redo, QKeySequence(Qt::CTRL | Qt::Key_Y)});
    editMenu->addAction(undoAct);
    editMenu->addAction(redoAct);
    editMenu->addSeparator();
    auto* insertAct = editMenu->addAction(QStringLiteral("&Insert Line"), QKeySequence(Qt::CTRL | Qt::Key_I),
                                          this, &MainWindow::insertLineAfterSelected);
    auto* deleteAct = editMenu->addAction(QStringLiteral("&Delete Line"), QKeySequence::Delete,
                                          this, &MainWindow::deleteSelectedLine);

    auto* windowMenu = menuBar()->addMenu(QStringLiteral("&Window"));
    windowMenu->addAction(m_effectDock->toggleViewAction());
    windowMenu->addAction(m_rawEditorDock->toggleViewAction());
    windowMenu->addAction(m_gridDock->toggleViewAction());
    windowMenu->addAction(m_timelineDock->toggleViewAction());
    windowMenu->addSeparator();
    windowMenu->addAction(QStringLiteral("Reset Premiere Layout"), this, &MainWindow::resetPremiereLayout);

    auto* toolbar = addToolBar(QStringLiteral("Main"));
    toolbar->setMovable(false);
    toolbar->addAction(newAct);
    toolbar->addAction(openAct);
    toolbar->addAction(saveAct);
    toolbar->addSeparator();
    toolbar->addAction(undoAct);
    toolbar->addAction(redoAct);
    toolbar->addSeparator();
    toolbar->addAction(insertAct);
    toolbar->addAction(deleteAct);
}

void MainWindow::newDocument() {
    m_model->setDocument(core::AssDocument::createDefault());
    m_undoStack->clear();
    m_currentFilePath.clear();
    selectRow(0);
    updateWindowTitle();
    statusBar()->showMessage(QStringLiteral("New ASS document created"), 3000);
}

bool MainWindow::openFile(const QString& filePath) {
    std::string err;
    auto doc = core::AssDocument::loadFromFile(filePath.toStdString(), &err);
    if (!doc) {
        statusBar()->showMessage(QString::fromStdString(err), 5000);
        return false;
    }

    m_model->setDocument(std::move(*doc));
    m_undoStack->clear();
    m_currentFilePath = filePath;

    if (const auto rx = m_model->document().scriptInfo("PlayResX")) {
        if (const auto ry = m_model->document().scriptInfo("PlayResY")) {
            m_programMonitor->setResolution(std::atoi(rx->c_str()), std::atoi(ry->c_str()));
        }
    }

    selectRow(m_model->rowCount() > 0 ? 0 : -1);
    updateWindowTitle();
    statusBar()->showMessage(QStringLiteral("Opened %1 (%2 lines)")
                                 .arg(QFileInfo(filePath).fileName())
                                 .arg(m_model->rowCount()), 4000);
    return true;
}

bool MainWindow::saveFile(const QString& filePath) {
    std::string err;
    if (!m_model->document().saveToFile(filePath.toStdString(), &err)) {
        statusBar()->showMessage(QString::fromStdString(err), 5000);
        return false;
    }
    m_currentFilePath = filePath;
    m_undoStack->setClean();
    updateWindowTitle();
    statusBar()->showMessage(QStringLiteral("Saved %1").arg(QFileInfo(filePath).fileName()), 3000);
    return true;
}

void MainWindow::selectRow(int row) {
    if (row < 0 || row >= m_model->rowCount()) {
        onActiveRowChanged(-1);
        return;
    }
    const QModelIndex idx = m_model->index(row, 0);
    m_subtitleGrid->setCurrentIndex(idx);
    m_subtitleGrid->selectRow(row);
    onActiveRowChanged(row);
}

void MainWindow::insertLineAfterSelected() {
    const int current = m_subtitleGrid->currentIndex().row();
    const int insertAt = (current >= 0) ? (current + 1) : m_model->rowCount();

    core::AssEvent ev;
    if (const auto* prev = m_model->eventAt(current)) {
        ev.start = prev->end;
        ev.end = prev->end + 3000;
        ev.style = prev->style;
    } else {
        ev.start = core::AssTime(0);
        ev.end = core::AssTime(3000);
    }

    m_undoStack->push(new InsertEventCommand(m_model, insertAt, ev));
    selectRow(insertAt);
}

void MainWindow::deleteSelectedLine() {
    const int current = m_subtitleGrid->currentIndex().row();
    if (current < 0 || current >= m_model->rowCount()) {
        return;
    }
    m_undoStack->push(new RemoveEventCommand(m_model, current));
    if (m_model->rowCount() > 0) {
        selectRow(std::min(current, m_model->rowCount() - 1));
    } else {
        selectRow(-1);
    }
}

void MainWindow::onActiveRowChanged(int row) {
    m_effectControls->setActiveRow(row);
    m_rawAssEditor->setActiveRow(row);
    m_timeline->setSelectedRow(row);

    if (const auto* ev = m_model->eventAt(row)) {
        m_programMonitor->setPreviewSubtitleText(QString::fromStdString(ev->visibleText()));
        m_programMonitor->setTimecode(QString::fromStdString(ev->start.toString()));
    } else {
        m_programMonitor->setPreviewSubtitleText(QString());
        m_programMonitor->setTimecode(QStringLiteral("0:00:00.00"));
    }
}

void MainWindow::updateWindowTitle() {
    const QString name = m_currentFilePath.isEmpty()
                             ? QStringLiteral("Untitled.ass")
                             : QFileInfo(m_currentFilePath).fileName();
    const QString dirtyMark = m_undoStack->isClean() ? QString() : QStringLiteral("*");
    setWindowTitle(QStringLiteral("%1%2 - AegiCut").arg(name, dirtyMark));
}

} // namespace aegicut::ui
