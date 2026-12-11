#include "MainWindow.hpp"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPluginLoader>
#include <QPushButton>
#include <QSemaphore>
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
    check(QMetaObject::invokeMethod(object, method, Qt::BlockingQueuedConnection), method);
}

template<class Predicate>
void waitFor(Predicate done, const char *message) {
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < 5000) {
        QCoreApplication::processEvents();
        QThread::msleep(1);
    }
    check(done(), message);
}

void testWorkflow(QPluginLoader &loader) {
    QSemaphore startEntered;
    QSemaphore releaseStart;
    MainWindow window;
    window.show();
    auto *attach = child<QAction>(window, "actConnect");
    auto *detach = child<QAction>(window, "actDisconnect");
    auto *start = child<QAction>(window, "actStart");
    auto *stop = child<QAction>(window, "actStop");
    auto *snap = child<QAction>(window, "actSnap");
    auto *recover = child<QAction>(window, "actRecover");
    auto *scan = child<QAction>(window, "actScan");
    auto *preview = child<QLabel>(window, "viewPreview");

    check(!start->isEnabled() && !stop->isEnabled(), "initial actions");
    waitFor([&] { return attach->isEnabled(); }, "asynchronous plugin scan");
    scan->trigger();
    waitFor([&] { return attach->isEnabled(); }, "rescan on the device thread");
    check(loader.isLoaded(), "worker loaded the test camera");
    auto *camera = loader.instance();
    check(camera && camera->thread() != QThread::currentThread(), "camera has device thread affinity");
    const auto count = [camera](const char *name) {
        int result = 0;
        check(QMetaObject::invokeMethod(camera, [&] {
            result = camera->property(name).toInt();
        }, Qt::BlockingQueuedConnection), name);
        return result;
    };
    const auto setCameraProperty = [camera](const char *name, const QVariant &value) {
        check(QMetaObject::invokeMethod(camera, [&] {
            camera->setProperty(name, value);
        }, Qt::BlockingQueuedConnection), name);
    };

    attach->trigger();
    waitFor([&] { return start->isEnabled(); }, "successful open");
    QPointer<QLineEdit> exposure = child<QLineEdit>(window, "Exposure");
    check(exposure->text() == "50" && child<QLineEdit>(window, "WidthMax")->isReadOnly(), "initial parameters");

    exposure->setText("150");
    check(QMetaObject::invokeMethod(exposure, "editingFinished"), "editingFinished");
    auto *undo = child<QAction>(window, "actUndo");
    auto *redo = child<QAction>(window, "actRedo");
    waitFor([&] { return undo->isEnabled(); }, "edit recorded in undo history");
    check(count("writes") == 1 && exposure->text() == "100", "single write and actual value");
    setCameraProperty("rejectWrite", true);
    undo->trigger();
    waitFor([&] { return undo->isEnabled(); }, "failed undo can be retried");
    check(count("writes") == 2 && exposure->text() == "100" && !redo->isEnabled(), "rejected undo");
    setCameraProperty("rejectWrite", false);
    undo->trigger();
    waitFor([&] { return redo->isEnabled(); }, "successful undo");
    check(exposure->text() == "50", "undo shows the actual device value");
    redo->trigger();
    waitFor([&] { return undo->isEnabled(); }, "successful redo");
    check(exposure->text() == "100", "redo shows the actual device value");

    setCameraProperty("startGate", QVariant::fromValue(static_cast<void *>(&releaseStart)));
    setCameraProperty("startEntered", QVariant::fromValue(static_cast<void *>(&startEntered)));
    start->trigger();
    waitFor([&] { return startEntered.available() != 0; }, "worker entered blocking Start");
    bool guiTick = false;
    QTimer::singleShot(0, &window, [&] { guiTick = true; });
    waitFor([&] { return guiTick; }, "GUI dispatches events while Start is blocked");
    check(!start->isEnabled() && !stop->isEnabled(), "actions wait for Start result");
    releaseStart.release();
    waitFor([&] { return stop->isEnabled(); }, "successful start");
    check(exposure && exposure.data() == child<QLineEdit>(window, "Exposure") &&
          exposure->text() == "75" && !exposure->isEnabled() && count("writes") == 4, "readback reuses editor");
    invoke(camera, "publishBurst");
    waitFor([&] {
        const auto image = preview->pixmap().toImage();
        return !image.isNull() && image.pixelColor(0, 0) == QColor(0, 255, 0);
    }, "continuous preview displays the latest frame");
    stop->trigger();
    check(!start->isEnabled() && !stop->isEnabled() && count("stops") == 1, "wait for stop acknowledgement");
    invoke(camera, "finishOldStop");
    QCoreApplication::processEvents();
    check(!start->isEnabled(), "old acknowledgement ignored");
    invoke(camera, "finishStop");
    waitFor([&] { return start->isEnabled(); }, "successful stop makes start available");

    snap->trigger();
    waitFor([&] { return stop->isEnabled(); }, "single acquisition started");
    invoke(camera, "publishFrame");
    invoke(camera, "publishBurst");
    check(count("stops") == 2, "device thread requests single-frame stop without processing GUI events");
    waitFor([&] { return !stop->isEnabled(); }, "GUI displays single-frame stop state");
    check(!start->isEnabled() && preview->pixmap().toImage().pixelColor(0, 0) == QColor(255, 0, 0),
          "snap displays the first frame");
    invoke(camera, "finishStop");
    waitFor([&] { return start->isEnabled(); }, "snap stop acknowledgement");
    start->trigger();
    waitFor([&] { return stop->isEnabled(); }, "start before simulated capture error");
    invoke(camera, "failCapture");
    waitFor([&] { return recover->isEnabled(); }, "capture error reported to GUI");
    check(recover->isEnabled() && detach->isEnabled() && !start->isEnabled(), "capture error enables recovery");

    setCameraProperty("rejectOpen", true);
    recover->trigger();
    waitFor([&] { return recover->isEnabled(); }, "failed recovery stays in error");
    check(!start->isEnabled(), "capture stays disabled after failed recovery");
    setCameraProperty("rejectOpen", false);
    recover->trigger();
    waitFor([&] { return start->isEnabled(); }, "successful recovery");
    check(!recover->isEnabled(), "recovery action disabled when ready");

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
    waitFor([&] { return attach->isEnabled(); }, "device closed");
    check(exposure.isNull() && attach->isEnabled(), "detach disposes of parameter editors");
    attach->trigger();
    waitFor([&] { return start->isEnabled(); }, "device reopened");
    start->trigger();
    waitFor([&] { return stop->isEnabled(); }, "start after reopen");
    run->clear();
    invoke(camera, "failCapture");
    waitFor([&] { return recover->isEnabled(); }, "reattached device reports failure");
    check(logs->toPlainText().count("模拟采集故障") == 1, "reattach does not multiply callbacks");
    recover->trigger();
    waitFor([&] { return start->isEnabled(); }, "recover before closing window");
    start->trigger();
    waitFor([&] { return stop->isEnabled(); }, "start before closing window");
    setCameraProperty("verifyClose", true);
    window.close();
    waitFor([&] { return !window.isVisible(); }, "window closes after device thread finishes");
    check(QFileInfo::exists(qEnvironmentVariable("FILMFORGE_TEST_DATA") + "/camera-closed"),
          "window closes the attached camera");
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
        testWorkflow(loader);
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
