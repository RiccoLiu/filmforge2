
#include "MainWindow.hpp"
#include "DeviceWorker.hpp"

#include <QDateTime>
#include <QPdfWriter>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QtWidgets>
#include <cmath>

#include "state_machine.hpp"

using namespace ff;

static void showParameterValue(QLineEdit *field, const QVariant &value) {
    const QSignalBlocker blocker(field);
    field->setProperty("deviceValue", value);
    field->setText(value.toString());
}

MainWindow::MainWindow() {
    auto dataPath = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (qEnvironmentVariableIsSet("FILMFORGE_TEST_DATA"))
        dataPath = qEnvironmentVariable("FILMFORGE_TEST_DATA");
    QDir().mkpath(dataPath);
    db_ = QDir(dataPath).filePath("filmforge.db");
    setWindowTitle("FilmForge 0.1.0");
    resize(1240, 780);
    auto *bar = addToolBar("采集");
    bar->setObjectName("toolMain");
    menuBar()->addMenu("文件");
    auto *edit = menuBar()->addMenu("编辑");
    auto *devices = menuBar()->addMenu("设备");
    auto *acq = menuBar()->addMenu("采集");
    menuBar()->addMenu("质控");
    auto *view = menuBar()->addMenu("视图");
    auto *help = menuBar()->addMenu("帮助");
    auto action = [&](QMenu *menu, QString id, QString label, QString shortcut, auto fn, bool toolbar = true) {
        auto *a = menu->addAction(label);
        a->setObjectName(id);
        acts_[id] = a;
        a->setShortcut(QKeySequence(shortcut));
        if (toolbar)
            bar->addAction(a);
        connect(a, &QAction::triggered, this, fn);
    };

    action(devices, "actRecover", "恢复连接", "", [this] { recover(); }, false);

    action(edit, "actUndo", "撤销", "", [this] { stepParameterHistory(ParameterAction::Undo); }, false);
    action(edit, "actRedo", "重做", "", [this] { stepParameterHistory(ParameterAction::Redo); }, false);
    acts_["actUndo"]->setShortcuts(QKeySequence::Undo);
    acts_["actRedo"]->setShortcuts(QKeySequence::Redo);
    action(devices, "actScan", "扫描设备", "F5", [this] { scan(); }, false);
    action(devices, "actConnect", "连接", "Ctrl+O", [this] { attach(); });
    action(devices, "actDisconnect", "断开", "Ctrl+W", [this] { detach(); });
    action(acq, "actSnap", "单次", "F8", [this] { start(true); });
    action(acq, "actStart", "连续", "Ctrl+R", [this] { start(false); });
    action(acq, "actStop", "停止", "Esc", [this] { stop(); });

    auto *lossless = acq->addAction("无损采集");
    lossless->setCheckable(true);
    connect(lossless, &QAction::toggled, this, [this](bool value) { lossless_ = value; });

    help->addAction("操作说明", this, [this] {
        QMessageBox::information(this, "影像操作", "滚轮缩放，左键拖动平移，右键设置测距起点。");
    });
    auto dock = [&](QString id, QString title, QWidget *content, Qt::DockWidgetArea area) {
        auto *d = new QDockWidget(title, this);
        d->setObjectName(id);
        d->setWidget(content);
        addDockWidget(area, d);
        view->addAction(d->toggleViewAction());
    };
    auto *left = new QWidget;
    auto *lv = new QVBoxLayout(left);
    tree_ = new QTreeWidget;
    tree_->setObjectName("treeDevices");
    tree_->setHeaderLabel("可用设备");
    lv->addWidget(tree_);
    auto *scanBtn = new QPushButton("扫描设备");
    scanBtn->setObjectName("btnScanDevices");
    connect(scanBtn, &QPushButton::clicked, acts_["actScan"], &QAction::trigger);
    lv->addWidget(scanBtn);
    dock("dockDevices", "设备", left, Qt::LeftDockWidgetArea);

    tabs_ = new QTabWidget;
    tabs_->setObjectName("tabCenter");
    setCentralWidget(tabs_);
    tabs_->setObjectName("tabCenter");
    preview_ = new QLabel("连接设备后开始采集");
    preview_->setObjectName("viewPreview");
    preview_->setAlignment(Qt::AlignCenter);
    preview_->setStyleSheet("background:#15181e;color:#bcd");
    preview_->setMinimumSize(120, 90);
    preview_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    image_ = new QLabel("ImageView");
    image_->setObjectName("viewImage");
    reportView_ = new QTextBrowser;
    reportView_->setObjectName("viewReport");
    tabs_->addTab(preview_, "2D 预览");
    tabs_->addTab(image_, "影像视图");
    tabs_->addTab(reportView_, "质控报告");

    auto *right = new QWidget;
    auto *v = new QVBoxLayout(right);
    form_ = new QFormLayout;
    v->addLayout(form_);
    v->addStretch();

    QSettings settings;
    auto slider = [&](QString name, QString key, int min, int max, int def) {
        auto *s = new QSlider(Qt::Horizontal);
        s->setObjectName(name);
        s->setRange(min, max);
        s->setValue(settings.value("display/" + key, def).toInt());
        v->addWidget(new QLabel(key));
        v->addWidget(s);
        return s;
    };
    ww_ = slider("sliderWW", "ww", 1, 65535, 65535);
    wl_ = slider("sliderWL", "wl", 0, 65535, 32768);
    gamma_ = slider("sliderGamma", "gamma", 10, 400, 100);
    invert_ = new QCheckBox("反转灰度");
    invert_->setChecked(settings.value("display/invert", false).toBool());
    v->addWidget(invert_);

    connect(invert_, &QCheckBox::toggled, this, [this] { preview(); });
    auto *autoLut = new QPushButton("自适应窗宽窗位");
    v->addWidget(autoLut);

    for (auto s : {ww_, wl_, gamma_})
        connect(s, &QSlider::valueChanged, this, [this] { preview(); });
    dock("dockParameters", "设备与显示参数", right, Qt::RightDockWidgetArea);

    logs_ = new QPlainTextEdit;
    logs_->setObjectName("tableLog");
    logs_->setReadOnly(true);
    logs_->setMaximumBlockCount(1000);
    auto *pane = new QWidget;
    auto *logBox = new QVBoxLayout(pane);
    auto *controls = new QHBoxLayout;
    logLevel_ = new QComboBox;
    logLevel_->setObjectName("logLevel");
    logLevel_->addItems({"全部级别", "TRACE", "INFO", "WARN", "ERROR"});
    logRun_ = new QLineEdit;
    logRun_->setObjectName("logRun");
    logRun_->setPlaceholderText("按 run_id 筛选");
    auto *clear = new QPushButton("清空");
    clear->setObjectName("btnClearLog");
    controls->addWidget(logLevel_);
    controls->addWidget(logRun_);
    controls->addWidget(clear);
    logBox->addLayout(controls);
    logBox->addWidget(logs_);
    connect(logLevel_, &QComboBox::currentIndexChanged, this, [this] { filterLog(); });
    connect(logRun_, &QLineEdit::textChanged, this, [this] { filterLog(); });
    connect(clear, &QPushButton::clicked, this, [this] {
        history_.clear();
        filterLog();
    });
    dock("dockLog", "运行日志", pane, Qt::BottomDockWidgetArea);
    status_ = new QLabel;
    statusBar()->addPermanentWidget(status_);
    connect(tree_, &QTreeWidget::currentItemChanged, this, [this] { buttons(); });
    previewTimer_.setInterval(33);
    connect(&previewTimer_, &QTimer::timeout, this, &MainWindow::preview);
    setupDeviceWorker();
    scan();
}

MainWindow::~MainWindow() {
    disconnect(tree_, &QTreeWidget::currentItemChanged, this, nullptr);
    shutdownDeviceWorker();
    deviceThread_.wait();
}

void MainWindow::closeEvent(QCloseEvent *event) {
    if (deviceWorker_) {
        event->ignore();
        shutdownDeviceWorker();
        return;
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::setupDeviceWorker() {
    deviceWorker_ = new DeviceWorker;
    deviceWorker_->moveToThread(&deviceThread_);
    connect(&deviceThread_, &QThread::finished, deviceWorker_, &QObject::deleteLater);
    connect(&deviceThread_, &QThread::finished, this, [this] {
        deviceWorker_ = nullptr;
        close();
    });

    connect(deviceWorker_, &DeviceWorker::scanned, this,
        [this](const QStringList &ids, const QStringList &warnings) {
            if (closing_)
                return;
            tree_->clear();
            for (qsizetype i = 0; i < ids.size(); ++i) {
                auto *item = new QTreeWidgetItem(tree_, {ids[i]});
                item->setData(0, Qt::UserRole, i);
            }
            tree_->setCurrentItem(tree_->topLevelItem(0));
            for (const auto &warning : warnings)
                log("WARN", warning);
            log("INFO", QString("发现 %1 个设备插件").arg(ids.size()));
            deviceRequestPending_ = false;
            buttons();
        });
    connect(deviceWorker_, &DeviceWorker::opened, this,
        [this](const QString &error, const QList<DeviceParam> &parameters) {
            if (closing_)
                return;
            deviceRequestPending_ = false;
            if (error.isEmpty()) {
                stateChange(DeviceEvent::Connect);
                updateParams(parameters);
            } else {
                log("ERROR", error);
            }
            buttons();
        });
    connect(deviceWorker_, &DeviceWorker::closed, this, [this](const QString &error) {
        if (closing_)
            return;
        deviceRequestPending_ = false;
        if (error.isEmpty()) {
            stateChange(DeviceEvent::Disconnect);
            updateParams({});
        } else {
            deviceFailed(error);
        }
        buttons();
    });
    connect(deviceWorker_, &DeviceWorker::recovered, this,
        [this](const QString &error, const QList<DeviceParam> &parameters) {
            if (closing_)
                return;
            if (!error.isEmpty()) {
                deviceFailed(error);
                return;
            }
            stateChange(DeviceEvent::RecoverDone);
            updateParams(parameters);
            buttons();
            log("INFO", "设备已恢复");
        });
    connect(deviceWorker_, &DeviceWorker::started, this,
        [this](const QString &error, const QList<DeviceParam> &parameters) {
            if (closing_)
                return;
            deviceRequestPending_ = false;
            if (error.isEmpty() && fsm_.Can(DeviceEvent::StartAcquire)) {
                reportView_->clear();
                stateChange(DeviceEvent::StartAcquire);
                updateParams(parameters);
                previewTimer_.start();
            } else if (!error.isEmpty()) {
                log("ERROR", error);
            }
            buttons();
        });
    connect(deviceWorker_, &DeviceWorker::stopped, this, [this](quint64 runId) {
        if (closing_ || runId != runId_ || !fsm_.Can(DeviceEvent::StopAcquire))
            return;
        previewTimer_.stop();
        stateChange(DeviceEvent::StopAcquire);
        buttons();
    });
    connect(deviceWorker_, &DeviceWorker::failed, this, &MainWindow::deviceFailed);
    connect(deviceWorker_, &DeviceWorker::snapshotReady, this, [this](quint64 runId, const FramePtr &frame) {
        if (closing_ || runId != runId_)
            return;
        if (fsm_.Can(DeviceEvent::RequestStop)) {
            previewTimer_.stop();
            stateChange(DeviceEvent::RequestStop);
            buttons();
        }
        if (fsm_.State() == DeviceState::Stopping)
            displayFrame(frame);
    });
    connect(deviceWorker_, &DeviceWorker::parameterWritten, this, &MainWindow::parameterWritten);

    deviceThread_.setObjectName("CameraDevice");
    deviceThread_.start();
}

void MainWindow::shutdownDeviceWorker() {
    if (!deviceWorker_ || closing_)
        return;
    closing_ = true;
    previewTimer_.stop();
    buttons();
    QMetaObject::invokeMethod(deviceWorker_, &DeviceWorker::shutdown, Qt::QueuedConnection);
}

void MainWindow::scan() {
    if (closing_ || deviceRequestPending_ || fsm_.State() != DeviceState::Disconnected)
        return;
    deviceRequestPending_ = true;
    buttons();
    QMetaObject::invokeMethod(deviceWorker_, &DeviceWorker::scan, Qt::QueuedConnection);
}

void MainWindow::attach() {
    if (closing_ || deviceRequestPending_ || !fsm_.Can(DeviceEvent::Connect))
        return;
    const auto *item = tree_->currentItem();
    if (!item)
        return;

    const auto index = item->data(0, Qt::UserRole).value<qsizetype>();
    QString path;
    if (item->text(0) == "ff.hik_camera") {
        bool accepted = false;
        const auto serial = QInputDialog::getText(this, "连接海康相机", "相机序列号（只有一台时可留空）",
                                                   QLineEdit::Normal, {}, &accepted);
        if (!accepted || closing_)
            return;
        path = serial.trimmed();
    }

    deviceRequestPending_ = true;
    buttons();
    QMetaObject::invokeMethod(deviceWorker_, &DeviceWorker::open, Qt::QueuedConnection, index, path);
}

void MainWindow::start(bool once) {
    if (closing_ || deviceRequestPending_ || !fsm_.Can(DeviceEvent::StartAcquire))
        return;

    if (auto *field = focusWidget(); field && form_->indexOf(field) >= 0)
        field->clearFocus();

    deviceRequestPending_ = true;
    ++runId_;
    buttons();
    QMetaObject::invokeMethod(deviceWorker_, &DeviceWorker::start, Qt::QueuedConnection, runId_, once);
}

void MainWindow::preview() {
    if (closing_ || fsm_.State() != DeviceState::Acquiring)
        return;
    const auto latest = deviceWorker_->takePreviewFrame();
    if (latest.runId == runId_ && latest.frame)
        displayFrame(latest.frame);
}

void MainWindow::displayFrame(const FramePtr &frame) {
    struct BufferOwner { FramePtr frame; };
    QImage::Format format;
    switch (frame->Format()) {
    case PixelFormat::Mono8:  format = QImage::Format_Grayscale8; break;
    case PixelFormat::Mono12:
    case PixelFormat::Mono16: format = QImage::Format_Grayscale16; break;
    case PixelFormat::RGB8:   format = QImage::Format_RGB888; break;
    default: return;
    }

    const QImage image(frame->Data(), frame->Width(), frame->Height(), frame->Stride(), format,
                       [](void *p) { delete static_cast<BufferOwner *>(p); }, new BufferOwner{frame});
    if (!image.isNull())
        preview_->setPixmap(QPixmap::fromImage(image).scaled(preview_->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

void MainWindow::stop() {
    if (closing_ || !fsm_.Can(DeviceEvent::RequestStop))
        return;
    previewTimer_.stop();
    stateChange(DeviceEvent::RequestStop);
    buttons();
    QMetaObject::invokeMethod(deviceWorker_, &DeviceWorker::stop, Qt::QueuedConnection);
}

void MainWindow::detach() {
    if (closing_ || deviceRequestPending_ || !fsm_.Can(DeviceEvent::Disconnect))
        return;
    deviceRequestPending_ = true;
    buttons();
    QMetaObject::invokeMethod(deviceWorker_, &DeviceWorker::close, Qt::QueuedConnection);
}

void MainWindow::recover() {
    if (closing_ || deviceRequestPending_ || !fsm_.Can(DeviceEvent::BeginRecover))
        return;
    stateChange(DeviceEvent::BeginRecover);
    buttons();
    QMetaObject::invokeMethod(deviceWorker_, &DeviceWorker::recover, Qt::QueuedConnection);
}

void MainWindow::deviceFailed(const QString &error) {
    if (closing_)
        return;
    log("ERROR", error);
    previewTimer_.stop();
    if (fsm_.Can(DeviceEvent::Fail)) {
        stateChange(DeviceEvent::Fail);
        buttons();
    }
}

void MainWindow::updateParams(const QList<DeviceParam> &parameters) {
    parameterHistory_.clear();
    parameterIndex_ = 0;
    if (form_->rowCount() == parameters.size()) {
        int row = 0;
        for (const auto &parameter : parameters) {
            auto *field = static_cast<QLineEdit *>(form_->itemAt(row, QFormLayout::FieldRole)->widget());
            if (field->objectName() != parameter.key)
                break;

            auto *label = static_cast<QLabel *>(form_->labelForField(field));
            label->setText(parameter.key + " " + parameter.unit);
            field->setReadOnly(parameter.readOnly);
            showParameterValue(field, parameter.value);
            ++row;
        }
        if (row == parameters.size())
            return;
    }

    rebuildParamForm(parameters);
}

void MainWindow::rebuildParamForm(const QList<DeviceParam> &parameters) {
    while (form_->rowCount())
        form_->removeRow(0);
    for (const auto &p : parameters) {
        auto *field = new QLineEdit;
        field->setObjectName(p.key);
        field->setReadOnly(p.readOnly);
        showParameterValue(field, p.value);
        form_->addRow(p.key + " " + p.unit, field);

        connect(field, &QLineEdit::editingFinished, this, [this, field] {
            if (field->text() != field->property("deviceValue").toString())
                writeParameter(field, field->text(), ParameterAction::Edit);
        });
    }
}

void MainWindow::writeParameter(QLineEdit *field, const QVariant &value, ParameterAction action) {
    if (closing_ || deviceRequestPending_ || parameterField_ || fsm_.State() != DeviceState::Idle || field->isReadOnly())
        return;

    parameterField_ = field;
    parameterAction_ = action;
    buttons();
    QMetaObject::invokeMethod(deviceWorker_, &DeviceWorker::writeParameter, Qt::QueuedConnection,
                              field->objectName(), value, field->property("deviceValue"));
}

void MainWindow::stepParameterHistory(ParameterAction action) {
    const auto index = action == ParameterAction::Undo ? parameterIndex_ - 1 : parameterIndex_;
    if (index < 0 || index >= parameterHistory_.size())
        return;
    const auto &change = parameterHistory_.at(index);
    auto *field = form_->parentWidget()->findChild<QLineEdit *>(change.key, Qt::FindDirectChildrenOnly);
    if (field)
        writeParameter(field, action == ParameterAction::Undo ? change.before : change.after, action);
}

void MainWindow::parameterWritten(const QString &error, const QVariant &before, const QVariant &after) {
    if (closing_ || !parameterField_)
        return;
    auto *field = parameterField_.data();
    parameterField_.clear();
    showParameterValue(field, after);

    if (!error.isEmpty()) {
        log("WARN", error);
    } else {
        switch (parameterAction_) {
        case ParameterAction::Edit:
            if (before.toString() != after.toString()) {
                parameterHistory_.resize(parameterIndex_);
                parameterHistory_.append({field->objectName(), before, after});
                ++parameterIndex_;
            }
            break;
        case ParameterAction::Undo:
            --parameterIndex_;
            break;
        case ParameterAction::Redo:
            ++parameterIndex_;
            break;
        }
    }
    buttons();
}

void MainWindow::buttons() {
    const auto state = fsm_.State();
    const bool ready = !closing_ && !deviceRequestPending_;
    const bool idle = ready && state == DeviceState::Idle;
    const bool canEdit = idle && !parameterField_;

    acts_["actScan"]->setEnabled(ready && state == DeviceState::Disconnected);
    acts_["actConnect"]->setEnabled(ready && fsm_.Can(DeviceEvent::Connect) && tree_->currentItem());
    acts_["actDisconnect"]->setEnabled(ready && (idle || state == DeviceState::Error));
    acts_["actRecover"]->setEnabled(ready && fsm_.Can(DeviceEvent::BeginRecover));
    acts_["actSnap"]->setEnabled(idle);
    acts_["actStart"]->setEnabled(idle);
    acts_["actStop"]->setEnabled(ready && fsm_.Can(DeviceEvent::RequestStop));
    acts_["actUndo"]->setEnabled(canEdit && parameterIndex_ > 0);
    acts_["actRedo"]->setEnabled(canEdit && parameterIndex_ < parameterHistory_.size());

    for (int i = 0; i < form_->count(); ++i)
        if (auto *widget = form_->itemAt(i)->widget())
            widget->setEnabled(canEdit);

    const char *states[] = {"未连接", "就绪", "采集中", "处理中", "错误", "恢复中", "停止中"};
    const auto status = closing_ ? "关闭中" : deviceRequestPending_ ? "设备操作中" : states[int(state)];
    status_->setText(QString("%1   |   16 bit   |   mm   |   OD   |   run=%2").arg(status).arg(runId_));
}

void MainWindow::log(QString level, QString message)
{
    const auto line = QString("[%1][%2][workstation][run=%3] %4")
                    .arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs), level)
                    .arg(runId_)
                    .arg(message);
    const bool filterActive = logLevel_->currentIndex() != 0 || !logRun_->text().trimmed().isEmpty();
    bool filteredEntryExpired = false;
    if (history_.size() >= 1000) {
        filteredEntryExpired = filterActive && matchesLogFilter(history_.front());
        history_.removeFirst();
    }
    const LogEntry entry{level, runId_, line};
    history_.append(entry);
    if (filteredEntryExpired)
        filterLog();
    else if (matchesLogFilter(entry))
        logs_->appendPlainText(line);
}

bool MainWindow::matchesLogFilter(const LogEntry &entry) const {
    const auto run = logRun_->text().trimmed();
    return (logLevel_->currentIndex() == 0 || logLevel_->currentText() == entry.level) &&
           (run.isEmpty() || run == QString::number(entry.runId));
}

void MainWindow::stateChange(const ff::DeviceEvent& e) {
    DeviceState cur = fsm_.State();
    Status st = fsm_.Apply(e);
    if(st) {
        DeviceState next = fsm_.State();
        log("INFO", QString("Status apply success, [%1] -> [%2]")
            .arg(QString::fromStdString(ff::ToString(cur)))
            .arg(QString::fromStdString(ff::ToString(next)))
        );
    } else {
        log("ERROR", QString("Status(%1) apply failed, event: %2")
            .arg(QString::fromStdString(ff::ToString(cur)))
            .arg(QString::fromStdString(ff::ToString(e)))
        );
    }
}

void MainWindow::filterLog() {
    QStringList lines;
    for (const auto &entry : history_)
        if (matchesLogFilter(entry))
            lines.append(entry.text);
    logs_->setPlainText(lines.join('\n'));
}

