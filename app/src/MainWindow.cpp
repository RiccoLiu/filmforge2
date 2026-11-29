
#include "MainWindow.hpp"

#include <QDateTime>
#include <QPdfWriter>
#include <QSaveFile>
#include <QtWidgets>
#include <cmath>

#include "state_machine.hpp"

using namespace ff;

class Change final : public QUndoCommand
{
    std::function<void(QVariant)> set_;
    QVariant before_, after_;

  public:
    Change(std::function<void(QVariant)> set, QVariant a, QVariant b) : set_(std::move(set)), before_(a), after_(b)
    {
    }
    void undo() override
    {
        set_(before_);
    }
    void redo() override
    {
        set_(after_);
    }
};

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
    auto *file = menuBar()->addMenu("文件");
    auto *edit = menuBar()->addMenu("编辑");
    auto *devices = menuBar()->addMenu("设备");
    auto *acq = menuBar()->addMenu("采集");
    auto *qc = menuBar()->addMenu("质控");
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

    action(
        devices, "actRecover", "恢复连接", "",
        [this] {
            if (!device_ || state_ != DeviceState::Error)
                return;
            state_ = DeviceState::Recovering;
            buttons();
            device_->Close();
            auto ok = device_->Open(path_);
            state_ = ok ? DeviceState::Idle : DeviceState::Error;
            hadError_ = !ok;
            buttons();
            log(ok ? "INFO" : "ERROR", ok ? "设备已恢复" : QString::fromStdString(ok.GetError().ToString()));
        },
        false);

    auto u = undo_.createUndoAction(this, "撤销");
    auto r = undo_.createRedoAction(this, "重做");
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

    // qc->addAction("导出历史趋势", this, [this] {
    //     auto file = QFileDialog::getSaveFileName(this, "导出复检趋势", "", "CSV (*.csv)");
    //     if (file.isEmpty())
    //         return;
    //     auto database = db_.toStdString();
    //     job([file, database] {
    //         auto csv = trendCsv(database);
    //         if (!csv)
    //             throw std::runtime_error(csv.error().toString());
    //         QSaveFile out(file);
    //         auto bytes = QByteArray::fromStdString(csv.value());
    //         if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit())
    //             throw std::runtime_error("无法导出趋势");
    //     });
    // });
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
#if 0
    connect(autoLut, &QPushButton::clicked, this, [this] {
        if (!corrected_ || job_)
            return;
        auto f = corrected_;
        job([this, f] {
            std::vector<uint32_t> histogram(65536);
            for (uint32_t y = 0; y < f->height(); ++y)
                for (uint32_t x = 0; x < f->width(); ++x)
                    ++histogram[f->pixels()[size_t(y) * f->stride() + x]];
            auto quantile = [&](double q) {
                uint64_t total = 0, target = uint64_t(std::ceil(double(f->width()) * f->height() * q));
                for (int i = 0; i < 65536; ++i)
                {
                    total += histogram[i];
                    if (total >= target)
                        return i;
                }
                return 65535;
            };
            int lo = quantile(.02), hi = quantile(.98);
            QMetaObject::invokeMethod(this, [this, lo, hi] {
                ww_->setValue(std::max(1, hi - lo));
                wl_->setValue((hi + lo) / 2);
            });
        });
    });
#endif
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
    logLevel_->addItems({"全部级别", "TRACE", "INFO", "WARN", "ERROR"});
    logRun_ = new QLineEdit;
    logRun_->setPlaceholderText("按 run_id 筛选");
    auto *clear = new QPushButton("清空");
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
#if 0
    auto *hud = new QLabel;
    hud->setObjectName("labelHud");
    statusBar()->addPermanentWidget(hud);
    connect(image_, &ImageView::hud, hud, &QLabel::setText);
    status_ = new QLabel;
    statusBar()->addPermanentWidget(status_);
    connect(image_, &ImageView::picked, this, [this](QString s) { statusBar()->showMessage(s); });
    connect(&pipe_, &PipelineController::stateChanged, this, [this](DeviceState s) {
        state_ = s == DeviceState::Idle && hadError_ ? DeviceState::Error : s;
        if (test_ == "stop" && s == DeviceState::Idle)
        {
            qApp->exit(frame_ && stopTime_.isValid() && stopTime_.elapsed() <= 200 ? 0 : 1);
            return;
        }
        if (s == DeviceState::Idle && previousCount_ && device_)
        {
            device_->setParameter("FrameCount", previousCount_);
            previousCount_ = 0;
        }
        buttons();
        if (s == DeviceState::Idle && !test_.isEmpty() && frame_)
            measure();
    });
    connect(&pipe_, &PipelineController::errorOccurred, this, [this](Error e) {
        hadError_ = true;
        log("ERROR", QString::fromStdString(e.toString()));
    });
    connect(&pipe_, &PipelineController::logLine, this, &MainWindow::log);
    connect(&pipe_, &PipelineController::prepared, this, &MainWindow::present, Qt::QueuedConnection);
    // restoreGeometry(settings.value("window/geometry").toByteArray());
    // restoreState(settings.value("window/state").toByteArray());
    // scan();
    // buttons();
#endif
}

MainWindow::~MainWindow() {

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
        if (loader->metaData()["IID"].toString() != "org.filmforge.IDevice/1.0")
            continue;
        auto *dev = qobject_cast<IDevice *>(loader->instance());
        if (!dev)
        {
            log("WARN", loader->errorString());
            continue;
        }
        auto *item = new QTreeWidgetItem(tree_, {QString(dev->Info().id.c_str())});
        item->setData(0, Qt::UserRole, int(loaders_.size()));
        // if (dev->pluginId() == "ff.mock_camera")
        //     tree_->setCurrentItem(item);

        loaders_.push_back(std::move(loader));
    }
    log("INFO", QString("发现 %1 个设备插件").arg(loaders_.size()));
    buttons();
}

void MainWindow::attach() {

}

void MainWindow::detach() {

}

void MainWindow::params() {
    undo_.clear();
    while (form_->rowCount())
        form_->removeRow(0);
    if (!device_)
        return;
    for (auto p : device_->Parameters())
    {
        auto *field = new QLineEdit(p.value.toString());
        field->setObjectName(p.key);
        form_->addRow(p.key + " " + p.unit, field);

//         struct DeviceParam {
//     QString     key;           // GenICam-like name, e.g. "ExposureTimeUs"
//     QString     displayName;
//     QString     unit;           // "µs"、"°C"、"%"
//     QString     description;
//     ParamType   type = ParamType::Real;
//     QVariant    value;
//     QVariant    minimum;
//     QVariant    maximum;
//     QStringList options;       // only for Enum
//     bool        readOnly = false;
// };

        connect(field, &QLineEdit::editingFinished, this, [this, p, field] {
            if (state_ != DeviceState::Idle)
                return;
            QVariant prev;
            for (auto n : device_->Parameters())
                if (n.key == p.key)
                    prev = n.value;
            QVariant next = field->text();
            auto ok = device_->SetParameter(p.key, next);
            if (!ok)
            {
                log("WARN", QString::fromStdString(ok.GetError().ToString()));
                field->setText(prev.toString());
                return;
            }
            if (prev.toString() != next.toString())
                undo_.push(new Change(
                    [this, key = p.key, field](QVariant v) {
                        if (state_ == DeviceState::Idle && device_)
                        {
                            device_->SetParameter(key, v);
                            field->setText(v.toString());
                        }
                    },
                    prev, next));
        });
    }
}
void MainWindow::preview() {
    
}

void MainWindow::start(bool once) {

}

void MainWindow::stop() {

}
void MainWindow::buttons()
{
#if 1
    bool idle = state_ == DeviceState::Idle && !busy_, off = state_ == DeviceState::Disconnected;
    // acts_["actViewFile"]->setEnabled(!busy_ && (idle || off));
    // acts_["actCompare"]->setEnabled(idle && corrected_ && cal_);
    acts_["actRecover"]->setEnabled(state_ == DeviceState::Error);
    // acts_["actConnect"]->setEnabled(off && tree_->currentItem());
    acts_["actDisconnect"]->setEnabled(idle || state_ == DeviceState::Error);
    acts_["actScan"]->setEnabled(off);
    acts_["actSnap"]->setEnabled(idle);
    acts_["actStart"]->setEnabled(idle);
    acts_["actStop"]->setEnabled(state_ == DeviceState::Acquiring || state_ == DeviceState::Processing);
    // acts_["actCalibrate"]->setEnabled(idle);
    // acts_["actMeasure"]->setEnabled(idle && frame_ && cal_);
    // acts_["actExport"]->setEnabled(idle && report_);
    // acts_["actOpenProject"]->setEnabled(off || idle);
    // acts_["actSaveProject"]->setEnabled(off || idle);
    // for (int i = 0; i < form_->count(); ++i)
    //     if (auto *w = form_->itemAt(i)->widget())
    //         w->setEnabled(idle);
    // const char *states[] = {"未连接", "就绪", "采集中", "处理中", "错误", "恢复中"};
    // status_->setText(
    //     QString("%1   |   16 bit   |   mm   |   OD   |   run=%2").arg(states[int(state_)]).arg(pipe_.runId()));
#endif
}

void MainWindow::log(QString level, QString message)
{
#if 1
    auto line = QString("[%1][%2][workstation][run=%3] %4")
                    .arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs), level)
                    .arg(333)// .arg(pipe_.runId())
                    .arg(message);
    if (history_.size() >= 1000)
        history_.removeFirst();
    history_.append(line);
    if ((logLevel_->currentIndex() == 0 || logLevel_->currentText() == level) &&
        (logRun_->text().isEmpty() || line.contains("[run=" + logRun_->text() + "]")))
        logs_->appendPlainText(line);
#endif
}

void MainWindow::filterLog() {
    
}

