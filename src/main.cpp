#include <QApplication>
#include <QMainWindow>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("AegiCut"));
    QApplication::setApplicationVersion(QStringLiteral("0.1.0"));

    QMainWindow window;
    window.setWindowTitle(QStringLiteral("AegiCut"));
    window.show();
    return app.exec();
}
