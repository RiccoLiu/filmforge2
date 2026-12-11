#include "DeviceWorker.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QJsonObject>
#include <QThread>

#include <utility>

using namespace ff;

static QString errorText(const Status &status) {
    return status ? QString{} : QString::fromStdString(status.GetError().ToString());
}

void DeviceWorker::scan() {
    unloadPlugins();
    QStringList ids;
    QStringList warnings;
    const QDir directory(QCoreApplication::applicationDirPath() + "/plugins");
    for (const auto &name : directory.entryList(QDir::Files)) {
        auto loader = std::make_unique<QPluginLoader>(directory.filePath(name));
        const auto iid = loader->metaData()["IID"].toString();
        if (iid != FF_DEVICE_IID) {
            if (iid.startsWith("org.filmforge.IDevice/"))
                warnings.append(QString("设备插件接口版本不匹配：%1 (%2)").arg(name, iid));
            continue;
        }
        auto *device = loader->load() ? qobject_cast<IDevice *>(loader->instance()) : nullptr;
        if (!device || device->thread() != thread()) {
            warnings.append(device ? QString("设备插件已在其他线程加载：%1").arg(name) : loader->errorString());
            loader->unload();
            continue;
        }
        ids.append(QString::fromStdString(device->Info().id));
        loaders_.push_back(std::move(loader));
    }
    emit scanned(ids, warnings);
}

void DeviceWorker::open(qsizetype index, const QString &path) {
    if (index < 0 || static_cast<std::size_t>(index) >= loaders_.size()) {
        emit opened("设备插件不存在，请重新扫描", {});
        return;
    }

    auto *device = qobject_cast<IDevice *>(loaders_[index]->instance());
    if (!device) {
        emit opened(loaders_[index]->errorString(), {});
        return;
    }
    const auto status = device->Open(path);
    if (!status) {
        emit opened(errorText(status), {});
        return;
    }

    device_ = device;
    path_ = path;
    const auto attachmentId = ++attachmentId_;
    connect(device_, &IDevice::frameReady, this, [this, attachmentId](FramePtr frame) {
        if (attachmentId == attachmentId_)
            receiveFrame(std::move(frame));
    });
    connect(device_, &IDevice::errorOccurred, this, [this, attachmentId](const Error &error) {
        if (attachmentId != attachmentId_)
            return;
        acceptingFrames_ = false;
        takePreviewFrame();
        emit failed(QString::fromStdString(error.ToString()));
    });
    connect(device_, &IDevice::acquisitionStopped, this, [this, attachmentId](quint64 runId) {
        if (attachmentId != attachmentId_ || runId != runId_)
            return;
        acceptingFrames_ = false;
        takePreviewFrame();
        emit stopped(runId);
    });
    emit opened({}, device_->Parameters());
}

void DeviceWorker::close() {
    const auto status = device_->Close();
    if (status) {
        ++attachmentId_;
        disconnect(device_, nullptr, this, nullptr);
        device_ = nullptr;
        acceptingFrames_ = false;
        takePreviewFrame();
    }
    emit closed(errorText(status));
}

void DeviceWorker::recover() {
    auto status = device_->Close();
    if (status)
        status = device_->Open(path_);
    emit recovered(errorText(status), status ? device_->Parameters() : QList<DeviceParam>{});
}

void DeviceWorker::start(quint64 runId, bool singleFrame) {
    const auto status = device_->Start(runId);
    if (!status) {
        emit started(errorText(status), {});
        return;
    }
    runId_ = runId;
    singleFrame_ = singleFrame;
    acceptingFrames_ = true;
    takePreviewFrame();
    emit started({}, device_->Parameters());
}

void DeviceWorker::stop() {
    if (!acceptingFrames_)
        return;
    acceptingFrames_ = false;
    takePreviewFrame();
    const auto status = device_->Stop();
    if (!status)
        emit failed(errorText(status));
}

void DeviceWorker::receiveFrame(FramePtr frame) {
    if (!acceptingFrames_ || !frame)
        return;
    if (singleFrame_) {
        emit snapshotReady(runId_, std::move(frame));
        stop();
        return;
    }
    QMutexLocker lock(&previewMutex_);
    previewFrame_ = {runId_, std::move(frame)};
}

DeviceWorker::PreviewFrame DeviceWorker::takePreviewFrame() {
    QMutexLocker lock(&previewMutex_);
    return std::exchange(previewFrame_, {});
}

void DeviceWorker::writeParameter(const QString &key, const QVariant &value, const QVariant &fallback) {
    const auto before = readParameter(key, fallback);
    const auto status = device_->SetParameter(key, value);
    emit parameterWritten(errorText(status), before, status ? readParameter(key, value) : before);
}

QVariant DeviceWorker::readParameter(const QString &key, const QVariant &fallback) const {
    for (const auto &parameter : device_->Parameters())
        if (parameter.key == key)
            return parameter.value;
    return fallback;
}

void DeviceWorker::unloadPlugins() {
    for (const auto &loader : loaders_)
        loader->unload();
    loaders_.clear();
}

void DeviceWorker::shutdown() {
    acceptingFrames_ = false;
    if (device_) {
        disconnect(device_, nullptr, this, nullptr);
        const auto status = device_->Close();
        if (!status)
            qWarning().noquote() << errorText(status);
        device_ = nullptr;
    }
    takePreviewFrame();
    unloadPlugins();
    thread()->quit();
}
