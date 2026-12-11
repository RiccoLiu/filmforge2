
#include "device_control.h"

namespace ff {

DeviceControl::DeviceControl(QObject *parent = nullptr) {

}

Result<std::list<PluginInfo>> DeviceControl::ScanPlugin(const QString& directory) {

}

Status DeviceControl::ConnectPlugin(const std::string& pluginFile) {

}

Status DeviceControl::DisconnectPlugin() {

}

Status DeviceControl::StartStreaming(CaptureMode mode) {

}

Status DeviceControl::StopStreaming() {

}

} // namespace ff

