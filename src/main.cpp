#include "ui/MainWindow.hpp"

#include <QApplication>
#include <QCoreApplication>

#include <clocale>

int main(int argc, char* argv[]) {
    // Force Desktop OpenGL on Windows before QApplication construction so
    // QOpenGLWidget + libmpv share a compatible WGL context (never ANGLE/GLES).
    QCoreApplication::setAttribute(Qt::AA_UseDesktopOpenGL);

    QApplication app(argc, argv);
    // Required by libmpv on non-English locales (e.g. Indonesian / European decimal commas)
    std::setlocale(LC_NUMERIC, "C");

    QApplication::setApplicationName(QStringLiteral("AegiCut"));
    QApplication::setApplicationVersion(QStringLiteral("0.2.0"));
    QApplication::setOrganizationName(QStringLiteral("AegiCut"));

    app.setStyleSheet(aegicut::ui::loadPremiereDarkStyleSheet());

    aegicut::ui::MainWindow window;
    bool openedFromCli = false;
    if (argc > 1) {
        openedFromCli = window.openFile(QString::fromLocal8Bit(argv[1]));
    }
    window.show();
    if (!openedFromCli) {
        window.checkCrashRecovery();
    }
    return app.exec();
}
