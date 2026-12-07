#include "mainwindow.h"
#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("GecTerm"));
    QApplication::setOrganizationName(QStringLiteral("QC"));

    MainWindow w;
    w.show();
    return app.exec();
}
