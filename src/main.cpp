#include "ui/MainWindow.hpp"

#include <QApplication>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("AegiCut"));
    QApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    QApplication::setOrganizationName(QStringLiteral("AegiCut"));

    app.setStyleSheet(aegicut::ui::loadPremiereDarkStyleSheet());

    aegicut::ui::MainWindow window;
    if (argc > 1) {
        window.openFile(QString::fromLocal8Bit(argv[1]));
    }
    window.show();
    return app.exec();
}
