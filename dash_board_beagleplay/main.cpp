#include "mainwindow.h"

#include <QApplication>
#include <QString>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    MainWindow window;

    // BeaglePlay 仪表盘默认全屏；PC 调试可加 --windowed 使用窗口模式
    if (app.arguments().contains(QStringLiteral("--windowed"))) {
        window.show();
    } else {
        window.showFullScreen();
    }

    return app.exec();
}
