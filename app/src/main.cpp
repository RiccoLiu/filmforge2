
#include "MainWindow.hpp"
#include <QApplication>
#include <QSettings>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <iostream>
int main(int argc, char **argv) {
    QSurfaceFormat gl;
    gl.setProfile(QSurfaceFormat::CoreProfile);
    gl.setVersion(3, 3);
    QSurfaceFormat::setDefaultFormat(gl);

    QApplication app(argc, argv);
    app.setOrganizationName("FilmForge");
    app.setApplicationName("FilmForge");
    qRegisterMetaType<ff::FramePtr>();
    qRegisterMetaType<ff::DeviceState>();
    qRegisterMetaType<ff::Error>();

    MainWindow w;
    w.show();
    return app.exec();
}

