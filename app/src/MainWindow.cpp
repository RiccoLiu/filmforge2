
#include "MainWindow.hpp"

#include <QDateTime>
#include <QPdfWriter>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QtWidgets>
#include <cmath>

#include "state_machine.hpp"

using namespace ff;

class Change final : public QUndoCommand
{
    std::function<bool(const QVariant &)> set_;
    QVariant before_, after_;
    bool firstRedo_ = true;

  public:
    Change(std::function<bool(const QVariant &)> set, QVariant a, QVariant b)
        : set_(std::move(set)), before_(std::move(a)), after_(std::move(b))
    {
    }
    void undo() override
    {
        if (!set_(before_))
            setObsolete(true);
    }
    void redo() override
    {
        // push() calls redo() even though the edit was already applied.
        if (firstRedo_) {
            firstRedo_ = false;
            return;
        }
        if (!set_(after_))
            setObsolete(true);
    }
};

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

    auto u = undo_.createUndoAction(this, "撤销");
    auto r = undo_.createRedoAction(this, "重做");
    u->setObjectName("actUndo");
    r->setObjectName("actRedo");
    u->setShortcut(QKeySequence::Undo);
    r->setShortcut(QKeySequence::Redo);
    edit->addAction(u);
    edit->addAction(r);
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
    scan();
}

MainWindow::~MainWindow() {
    disconnect(tree_, &QTreeWidget::currentItemChanged, this, nullptr);
    if (device_) {
        disconnectDeviceSignals();
        device_->Close();
        device_ = nullptr;
    }
}


void MainWindow::scan() {
    if (device_)
        return;
    tree_->clear();
    loaders_.clear();
    QDir dir(QCoreApplication::applicationDirPath() + "/plugins");
    for (auto &path : dir.entryList(QDir::Files))
    {
        auto loader = std::make_unique<QPluginLoader>(dir.filePath(path));
        const auto iid = loader->metaData()["IID"].toString();
        if (iid != FF_DEVICE_IID) {
            if (iid.startsWith("org.filmforge.IDevice/"))
                log("WARN", QString("设备插件接口版本不匹配：%1 (%2)").arg(path, iid));
            continue;
        }
        auto *dev = qobject_cast<IDevice *>(loader->instance());
        if (!dev)
        {
            log("WARN", loader->errorString());
            continue;
        }
        auto *item = new QTreeWidgetItem(tree_, {QString(dev->Info().id.c_str())});
        item->setData(0, Qt::UserRole, int(loaders_.size()));
        loaders_.push_back(std::move(loader));
    }
    tree_->setCurrentItem(tree_->topLevelItem(0));
    log("INFO", QString("发现 %1 个设备插件").arg(loaders_.size()));
    buttons();
}

void MainWindow::attach() {
    if (device_ || !fsm_.Can(DeviceEvent::Connect))
        return;

    auto item = tree_->currentItem();
    if (!item) {
        return;
    }
    IDevice *d = qobject_cast<IDevice *>(loaders_.at(item->data(0, Qt::UserRole).toInt())->instance());
    if (!d)
        return;
    const DeviceInfo& info = d->Info();
    if (info.id == "ff.hik_camera") {
        bool accepted = false;
        const auto serial = QInputDialog::getText(this, "连接海康相机", "相机序列号（只有一台时可留空）",
                                           QLineEdit::Normal, {}, &accepted);
        if (!accepted)
            return;
        path_ = serial.trimmed();
    } else {
        path_.clear();
    }

    auto status = d->Open(path_);
    if (!status)     {
        log("ERROR", QString::fromStdString(status.GetError().ToString()));
        return;
    }
    device_ = d;
    const auto attachmentId = deviceAttachmentId_;
    deviceErrorConnection_ = connect(device_, &IDevice::errorOccurred, this,
        [this, attachmentId](const Error &error) {
            if (attachmentId == deviceAttachmentId_)
                deviceFailed(error);
        });
    deviceStoppedConnection_ = connect(device_, &IDevice::acquisitionStopped, this,
        [this, attachmentId](quint64 runId) {
            if (attachmentId != deviceAttachmentId_ || runId != runId_ || fsm_.State() != DeviceState::Stopping)
                return;
            stateChange(DeviceEvent::StopAcquire);
            buttons();
        });
    deviceFrameConnection_ = connect(device_, &IDevice::frameReady, this,
        [this, attachmentId](ff::FramePtr frame) {
            if (attachmentId != deviceAttachmentId_ || fsm_.State() != DeviceState::Acquiring || !frame)
                return;

            if (singleFrame_)
                stop();

            struct BufferOwner { ff::FramePtr frame_ptr; };

            QImage::Format fmt = QImage::Format_Invalid;
            switch (frame->Format()) {
            case ff::PixelFormat::Mono8:  fmt = QImage::Format_Grayscale8;  break;
            case ff::PixelFormat::Mono12:
            case ff::PixelFormat::Mono16: fmt = QImage::Format_Grayscale16; break;
            case ff::PixelFormat::RGB8:   fmt = QImage::Format_RGB888; break;
            default: return;
            }

            QImage img(frame->Data(), frame->Width(), frame->Height(), frame->Stride(), fmt,
                [](void* p) { delete static_cast<BufferOwner*>(p); }, new BufferOwner{frame});
            if (img.isNull())
                return;

            preview_->setPixmap(QPixmap::fromImage(img).scaled(preview_->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        });

    stateChange(DeviceEvent::Connect);
    updateParams();
    buttons();
}


void MainWindow::start(bool once) {
    if (!device_ || !fsm_.Can(DeviceEvent::StartAcquire))
        return;

    if (auto *field = focusWidget(); field && form_->indexOf(field) >= 0)
        field->clearFocus();

    auto status = device_->Start(++runId_);
    if (!status) {
        log("ERROR", QString::fromStdString(status.GetError().ToString()));
        buttons();
        return;
    }

    singleFrame_ = once;
    reportView_->clear();
    stateChange(DeviceEvent::StartAcquire);
    updateParams();
    buttons();
}

void MainWindow::preview()
{
}

void MainWindow::stop() {
    if (!device_ || !fsm_.Can(DeviceEvent::RequestStop))
        return;
    stateChange(DeviceEvent::RequestStop);
    buttons();
    const auto status = device_->Stop();
    if (!status)
        deviceFailed(status.GetError());
}

void MainWindow::detach() {
    if (!device_ || !fsm_.Can(DeviceEvent::Disconnect))
        return;
    auto status = device_->Close();
    if (!status) {
        deviceFailed(status.GetError());
        return;
    }

    disconnectDeviceSignals();
    device_ = nullptr;
    stateChange(DeviceEvent::Disconnect);
    updateParams();
    buttons();
}

void MainWindow::disconnectDeviceSignals() {
    // Queued signals from this attachment may still arrive after disconnect().
    ++deviceAttachmentId_;
    QObject::disconnect(deviceErrorConnection_);
    QObject::disconnect(deviceFrameConnection_);
    QObject::disconnect(deviceStoppedConnection_);
    deviceErrorConnection_ = {};
    deviceFrameConnection_ = {};
    deviceStoppedConnection_ = {};
}

void MainWindow::recover() {
    if (!device_ || !fsm_.Can(DeviceEvent::BeginRecover))
        return;
    stateChange(DeviceEvent::BeginRecover);
    buttons();

    auto status = device_->Close();
    if (status)
        status = device_->Open(path_);
    if (!status) {
        deviceFailed(status.GetError());
        return;
    }

    stateChange(DeviceEvent::RecoverDone);
    updateParams();
    buttons();
    log("INFO", "设备已恢复");
}

void MainWindow::deviceFailed(const Error &error) {
    log("ERROR", QString::fromStdString(error.ToString()));
    if (fsm_.Can(DeviceEvent::Fail)) {
        stateChange(DeviceEvent::Fail);
        buttons();
    }
}

void MainWindow::updateParams() {
    undo_.clear();
    const auto parameters = device_ ? device_->Parameters() : QList<DeviceParam>{};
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

        connect(field, &QLineEdit::editingFinished, this, [this, key = p.key, field] {
            if (!device_ || fsm_.State() != DeviceState::Idle || field->isReadOnly())
                return;

            const auto before = readParameter(key, field->property("deviceValue"));
            auto write = [this, key, field](const QVariant &value) {
                if (!device_ || fsm_.State() != DeviceState::Idle || field->isReadOnly())
                    return false;
                const auto status = device_->SetParameter(key, value);
                if (!status) {
                    log("WARN", QString::fromStdString(status.GetError().ToString()));
                    return false;
                }
                showParameterValue(field, readParameter(key, value));
                return true;
            };
            if (!write(field->text())) {
                showParameterValue(field, before);
                return;
            }

            const auto after = field->property("deviceValue");
            if (before.toString() != after.toString())
                undo_.push(new Change(std::move(write), before, after));
        });
    }
}

QVariant MainWindow::readParameter(const QString &key, const QVariant &fallback) const {
    for (const auto &parameter : device_->Parameters())
        if (parameter.key == key)
            return parameter.value;
    return fallback;
}

void MainWindow::buttons()
{
    bool idle = fsm_.State() == DeviceState::Idle;
    auto state = fsm_.State();

    acts_["actScan"]->setEnabled(fsm_.State() == DeviceState::Disconnected);
    acts_["actConnect"]->setEnabled(fsm_.Can(DeviceEvent::Connect) && tree_->currentItem());
    acts_["actDisconnect"]->setEnabled(idle || state == DeviceState::Error);
    acts_["actRecover"]->setEnabled(fsm_.Can(DeviceEvent::BeginRecover));
    acts_["actSnap"]->setEnabled(idle);
    acts_["actStart"]->setEnabled(idle);
    acts_["actStop"]->setEnabled(fsm_.State() == DeviceState::Acquiring);

    for (int i = 0; i < form_->count(); ++i)
        if (auto *w = form_->itemAt(i)->widget())
            w->setEnabled(idle);

    const char *states[] = {"未连接", "就绪", "采集中", "处理中", "错误", "恢复中", "停止中"};
    status_->setText(
        QString("%1   |   16 bit   |   mm   |   OD   |   run=%2").arg(states[int(state)]).arg(runId_));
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

