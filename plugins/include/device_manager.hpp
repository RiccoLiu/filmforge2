
#pragma once

#include <QDir>
#include <QList>
#include <QObject>
#include <QPluginLoader>
#include <QString>
#include <memory>

#include "device.hpp"

namespace ff {

struct DeviceHandle {
    QString pluginFile;
    DeviceInfo info;
    IDevice* device = nullptr;                    // owned by the loader
    std::shared_ptr<QPluginLoader> loader;        // MUST outlive `device`
    QString uri;   // selects this entry inside its plugin ("" = default)
};

class DeviceManager : public QObject {
    Q_OBJECT
public:
    explicit DeviceManager(QObject* parent = nullptr);

    int ScanPlugin(const QString& directory) {}
    QList<DeviceInfo> Discovered() const {}

    bool OpenDevice(const QString& id, const QString& uri = QString()) {}
    void CloseDevice(const QString& id) {}
    bool StartStream(const QString& id, const QVariantMap& config = {}) {}
    void StopStream(const QString& id) {}

    bool IsDiscovered(const QString& id) const {}
    bool IsDeviceOpen(const QString& id) const {}
    bool IsStreaming(const QString& id) const {}

    /// 当前所有已打开设备的 id 列表
    QStringList OpenDeviceIds() const {}
    IDevice* Device(const QString& id) const {}
    void ReleaseAll() {}

signals:
    void logMessage(const QString& level, const QString& text);

    void deviceOpened(const QString& id);
    void deviceClosed(const QString& id);
    void deviceError(const QString& id, const QString& message);

    void streamStarted(const QString& id);
    void streamStopped(const QString& id);
    void streamError(const QString& id, const QString& message);

private:
    QList<DeviceHandle>             devices_;    // scan 结果
    QHash<QString, DeviceHandle>    active_;     // id -> 运行时状态
};

} // namespace ff
