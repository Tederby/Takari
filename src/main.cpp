#include "ui/MainWindow.hpp"

#include <QApplication>

#include <clocale>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    // Required by libmpv on non-English locales (e.g. Indonesian / European decimal commas)
    std::setlocale(LC_NUMERIC, "C");

    QApplication::setApplicationName(QStringLiteral("AegiCut"));
    QApplication::setApplicationVersion(QStringLiteral("0.2.0"));
    QApplication::setOrganizationName(QStringLiteral("AegiCut"));

    app.setStyleSheet(aegicut::ui::loadPremiereDarkStyleSheet());

    aegicut::ui::MainWindow window;
    if (argc > 1) {
        window.openFile(QString::fromLocal8Bit(argv[1]));
    }
    window.show();
    return app.exec();
}
