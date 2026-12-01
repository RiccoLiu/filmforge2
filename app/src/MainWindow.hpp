#pragma once
// #include "ImageView.hpp"
// #include "ff/PipelineController.hpp"
// #include "ff/Report.hpp"
#include <QElapsedTimer>
#include <QMainWindow>
#include <QMetaObject>
#include <QPluginLoader>
#include <QPointer>
#include <QThread>
#include <QUndoStack>
#include <cstdint>
#include <functional>
#include "device.hpp"

#include "state_machine.hpp"

class QCheckBox;
class QComboBox;
class QLineEdit;
class QTreeWidget;
class QFormLayout;
class QLabel;
class QPlainTextEdit;
class QTextBrowser;
class QSlider;
class QTabWidget;
// class QAction;
class MainWindow : public QMainWindow
{
  public:
    MainWindow();
    ~MainWindow() override;
    // void selftest(const QString &);

  private:
    void scan();
    void attach();
    void detach();
    void recover();
    void disconnectDeviceSignals();
    void deviceFailed(const ff::Error &error);
    void updateParams();
    void rebuildParamForm(const QList<ff::DeviceParam> &parameters);
    QVariant readParameter(const QString &key, const QVariant &fallback) const;
    void start(bool once);
    void stop();
    void buttons();
    // void measure();
    // void calibrate();
    // void exportReport();
    // void viewFile(QString file);
    // void compare();
    // void project(bool write);
    void preview();
    void log(QString, QString);
    void filterLog();

    struct LogEntry {
        QString level;
        std::uint64_t runId;
        QString text;
    };
    bool matchesLogFilter(const LogEntry &entry) const;

    void stateChange(const ff::DeviceEvent& e);

private:
    uint64_t runId_ {0};

    QString path_, db_;
    ff::IDevice *device_ = nullptr;
    QMetaObject::Connection deviceErrorConnection_;
    QMetaObject::Connection deviceFrameConnection_;
    QMetaObject::Connection deviceStoppedConnection_;
    std::uint64_t deviceAttachmentId_ = 0;
    ff::StateMachine fsm_;

    QLabel *status_;

    bool lossless_ = false;
    bool singleFrame_ = false;
    std::map<QString, QAction *> acts_;

    QUndoStack undo_;
    QTreeWidget *tree_;
    QTabWidget *tabs_;
    QLabel *preview_;
    QLabel *image_;
    QTextBrowser *reportView_;

    QFormLayout *form_;
    QCheckBox *invert_;
    QSlider *ww_, *wl_, *gamma_;
    std::vector<std::unique_ptr<QPluginLoader>> loaders_;

    QPlainTextEdit *logs_;

    QList<LogEntry> history_;
    QComboBox *logLevel_;
    QLineEdit *logRun_;
};
