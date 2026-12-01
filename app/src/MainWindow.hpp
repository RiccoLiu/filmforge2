#pragma once
// #include "ImageView.hpp"
// #include "ff/PipelineController.hpp"
// #include "ff/Report.hpp"
#include <QMainWindow>
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <cstdint>
#include <map>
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
class DeviceWorker;
class MainWindow : public QMainWindow
{
  public:
    MainWindow();
    ~MainWindow() override;
    // void selftest(const QString &);

  private:
    void closeEvent(QCloseEvent *event) override;
    void setupDeviceWorker();
    void shutdownDeviceWorker();
    void scan();
    void attach();
    void detach();
    void recover();
    void deviceFailed(const QString &error);
    void updateParams(const QList<ff::DeviceParam> &parameters);
    void rebuildParamForm(const QList<ff::DeviceParam> &parameters);
    enum class ParameterAction { Edit, Undo, Redo };
    void writeParameter(QLineEdit *field, const QVariant &value, ParameterAction action);
    void stepParameterHistory(ParameterAction action);
    void parameterWritten(const QString &error, const QVariant &before, const QVariant &after);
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
    void displayFrame(const ff::FramePtr &frame);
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
    quint64 runId_ = 0;
    QString db_;
    QThread deviceThread_;
    DeviceWorker *deviceWorker_ = nullptr;
    bool deviceRequestPending_ = false;
    bool closing_ = false;
    QTimer previewTimer_{this};
    ff::StateMachine fsm_;

    QLabel *status_;

    bool lossless_ = false;
    std::map<QString, QAction *> acts_;

    struct ParameterChange {
        QString key;
        QVariant before;
        QVariant after;
    };
    QList<ParameterChange> parameterHistory_;
    qsizetype parameterIndex_ = 0;
    QPointer<QLineEdit> parameterField_;
    ParameterAction parameterAction_ = ParameterAction::Edit;
    QTreeWidget *tree_;
    QTabWidget *tabs_;
    QLabel *preview_;
    QLabel *image_;
    QTextBrowser *reportView_;

    QFormLayout *form_;
    QCheckBox *invert_;
    QSlider *ww_, *wl_, *gamma_;

    QPlainTextEdit *logs_;

    QList<LogEntry> history_;
    QComboBox *logLevel_;
    QLineEdit *logRun_;
};
