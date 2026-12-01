#include "MainWindow.hpp"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>

#include <iostream>
#include <stdexcept>

namespace {

void check(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

template<class T>
T *child(MainWindow &window, const char *name) {
    auto *result = window.findChild<T *>(QString::fromLatin1(name));
    check(result != nullptr, name);
    return result;
}

void invoke(QObject *object, const char *method) {
    check(QMetaObject::invokeMethod(object, method), method);
}

void testWorkflow(QObject *camera) {
    MainWindow window;
    auto *attach = child<QAction>(window, "actConnect");
    auto *detach = child<QAction>(window, "actDisconnect");
    auto *start = child<QAction>(window, "actStart");
    auto *stop = child<QAction>(window, "actStop");
    auto *snap = child<QAction>(window, "actSnap");
    auto *recover = child<QAction>(window, "actRecover");
    const auto count = [camera](const char *name) { return camera->property(name).toInt(); };

    check(attach->isEnabled() && !start->isEnabled() && !stop->isEnabled(), "initial actions");
    attach->trigger();
    QPointer<QLineEdit> exposure = child<QLineEdit>(window, "Exposure");
    check(exposure->text() == "50" && child<QLineEdit>(window, "WidthMax")->isReadOnly(), "initial parameters");

    exposure->setText("150");
    invoke(exposure, "editingFinished");
    check(count("writes") == 1 && exposure->text() == "100", "single write and actual value");
    auto *undo = child<QAction>(window, "actUndo");
    auto *redo = child<QAction>(window, "actRedo");
    check(undo->isEnabled(), "edit recorded in undo stack");
    camera->setProperty("rejectWrite", true);
    undo->trigger();
    check(count("writes") == 2 && exposure->text() == "100" && !redo->isEnabled(), "rejected undo");
    camera->setProperty("rejectWrite", false);

    start->trigger();
    check(exposure && exposure.data() == child<QLineEdit>(window, "Exposure") &&
          exposure->text() == "75" && !exposure->isEnabled() && count("writes") == 2, "readback reuses editor");
    stop->trigger();
    check(!start->isEnabled() && !stop->isEnabled() && count("stops") == 1, "wait for stop acknowledgement");
    invoke(camera, "finishOldStop");
    check(!start->isEnabled(), "old acknowledgement ignored");
    invoke(camera, "finishStop");
    check(start->isEnabled(), "successful stop makes start available");

    snap->trigger();
    invoke(camera, "publishFrame");
    invoke(camera, "publishFrame");
    check(count("stops") == 2 && !start->isEnabled() &&
          !child<QLabel>(window, "viewPreview")->pixmap().isNull(), "snap displays one frame and stops");
    invoke(camera, "finishStop");
    start->trigger();
    invoke(camera, "failCapture");
    check(recover->isEnabled() && detach->isEnabled() && !start->isEnabled(), "capture error enables recovery");

    camera->setProperty("rejectOpen", true);
    recover->trigger();
    check(recover->isEnabled() && !start->isEnabled(), "failed recovery stays in error");
    camera->setProperty("rejectOpen", false);
    recover->trigger();
    check(start->isEnabled() && !recover->isEnabled(), "successful recovery");

    auto *logs = child<QPlainTextEdit>(window, "tableLog");
    auto *level = child<QComboBox>(window, "logLevel");
    auto *run = child<QLineEdit>(window, "logRun");
    level->setCurrentText("ERROR");
    run->setText("1");
    check(logs->toPlainText().isEmpty(), "filter by run");
    run->setText("3");
    check(logs->toPlainText().contains("模拟采集故障") && !logs->toPlainText().contains("[INFO]"), "filter history");
    child<QPushButton>(window, "btnClearLog")->click();
    check(logs->toPlainText().isEmpty(), "clear logs");

    detach->trigger();
    check(exposure.isNull() && attach->isEnabled(), "detach disposes of parameter editors");
    attach->trigger();
    start->trigger();
    run->clear();
    invoke(camera, "failCapture");
    check(logs->toPlainText().count("模拟采集故障") == 1, "reattach does not multiply callbacks");
    recover->trigger();
    start->trigger();
    camera->setProperty("closes", 0);
}

} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QTemporaryDir data(QDir::current().filePath("ff_app_test_data-XXXXXX"));
    try {
        if (!data.isValid())
            throw std::runtime_error(data.errorString().toStdString());
        check(app.arguments().size() == 2, "test camera plugin path");
        qputenv("FILMFORGE_TEST_DATA", data.path().toUtf8());
        QPluginLoader loader(app.arguments().at(1));
        QObject *camera = loader.instance();
        if (!camera)
            throw std::runtime_error(loader.errorString().toStdString());
        testWorkflow(camera);
        check(camera->property("closes").toInt() == 1, "window closes the attached camera");
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
