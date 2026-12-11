#ifndef DEVICE_CONTROL_H
#define DEVICE_CONTROL_H

#include "device.hpp"
#include "plugin_manager.h"

namespace ff {

enum class CaptureMode { Continuous, SingleFrame };

class DeviceControl : public QObject {
    Q_OBJECT
public:
    explicit DeviceControl(QObject *parent = nullptr);

    Result<std::list<PluginInfo>> ScanPlugin(const QString& directory);

    Status ConnectPlugin(const std::string& pluginFile);
    Status DisconnectPlugin();

    Status StartStreaming(CaptureMode mode);
    Status StopStreaming();

Q_SIGNALS:

private:
    QThread workerThread_;
    IDevice* device_;

    ff::StateMachine fsm_;
};

} // namespace ff


#endif // DEVICE_CONTROL_H
