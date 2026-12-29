#include "ui/app/MainWindow.hpp"

#include <QApplication>
#include <QCoreApplication>
#include <QIcon>
#include <QSurfaceFormat>

#include <clocale>

int main(int argc, char* argv[]) {
    // Force Desktop OpenGL on Windows before QApplication construction so
    // QOpenGLWidget + libmpv share a compatible WGL context (never ANGLE/GLES).
    QCoreApplication::setAttribute(Qt::AA_UseDesktopOpenGL);

    // Configure an explicit OpenGL 3.3 Compatibility surface format before QApplication
    // so Windows WGL + Qt6 QOpenGLWidget FBO creation stays compatible with libmpv_render.
    QSurfaceFormat glFormat = QSurfaceFormat::defaultFormat();
    glFormat.setRenderableType(QSurfaceFormat::OpenGL);
    glFormat.setVersion(3, 3);
    glFormat.setProfile(QSurfaceFormat::CompatibilityProfile);
    glFormat.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    QSurfaceFormat::setDefaultFormat(glFormat);

    QApplication app(argc, argv);
    // Disable slow Qt popup/dropdown/menu animations (cause severe FPS drops over OpenGL on Windows)
    QApplication::setEffectEnabled(Qt::UI_AnimateMenu, false);
    QApplication::setEffectEnabled(Qt::UI_FadeMenu, false);
    QApplication::setEffectEnabled(Qt::UI_AnimateCombo, false);
    QApplication::setEffectEnabled(Qt::UI_AnimateTooltip, false);
    QApplication::setEffectEnabled(Qt::UI_FadeTooltip, false);

    // Required by libmpv on non-English locales (e.g. Indonesian / European decimal commas)
    std::setlocale(LC_NUMERIC, "C");

    QApplication::setApplicationName(QStringLiteral("Takari"));
    QApplication::setApplicationVersion(QStringLiteral("0.3.0"));
    QApplication::setOrganizationName(QStringLiteral("Takari"));

    app.setStyleSheet(aegicut::ui::loadPremiereDarkStyleSheet());
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/takari.svg")));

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
