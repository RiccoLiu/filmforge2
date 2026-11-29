#pragma once
// #include "ImageView.hpp"
// #include "ff/PipelineController.hpp"
// #include "ff/Report.hpp"
#include <QElapsedTimer>
#include <QMainWindow>
#include <QPluginLoader>
#include <QPointer>
#include <QThread>
#include <QUndoStack>
#include <functional>
#include "device.hpp"
class QCheckBox;
class QComboBox;
class QLineEdit;
class QTreeWidget;
class QFormLayout;
// class QLabel;
class QPlainTextEdit;
class QTextBrowser;
class QSlider;
// class QTabWidget;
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
    void params();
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
private:
    QString path_, db_;
    ff::IDevice *device_ = nullptr;
    ff::DeviceState state_ = ff::DeviceState::Disconnected;

    bool busy_ = false, lossless_ = false, hadError_ = false;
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

    QStringList history_;
    QComboBox *logLevel_;
    QLineEdit *logRun_;
    // void job(std::function<void()>);
    // void present(ff::FramePtr, ff::FramePtr, std::shared_ptr<const ff::TilePyramid>);
    // ff::IDevice *device_ = nullptr;
    // std::vector<std::unique_ptr<QPluginLoader>> loaders_;
    // ff::PipelineController pipe_;
    // std::optional<ff::CalibrationSet> cal_;
    // std::optional<ff::QcReport> report_;
    // ff::DeviceState state_ = ff::DeviceState::Disconnected;
    // ff::LutParams lut_;
    // ff::FramePtr frame_, corrected_;
    // std::map<QString, QAction *> acts_;
    // QTreeWidget *tree_;
    // QFormLayout *form_;
    // QTabWidget *tabs_;
    // QLabel *preview_;
    // ImageView *image_;
    // QTextBrowser *reportView_;
    // QPlainTextEdit *logs_;
    // QLabel *status_;
    // QUndoStack undo_;
    // QThread *job_ = nullptr;
    // QString path_, test_, db_;
    // QCheckBox *invert_;
    // QSlider *ww_, *wl_, *gamma_;
    // bool busy_ = false, lossless_ = false, hadError_ = false;
    // QElapsedTimer stopTime_;
    // int previousCount_ = 0;
};
