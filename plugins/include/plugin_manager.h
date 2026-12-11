
#ifndef PLUGIN_MANAGER_H
#define PLUGIN_MANAGER_H

#include <iostream>
#include <QDir>
#include <QString>
#include <QFileInfo>
#include <QPluginLoader>
#include <QThread>
#include <QList>

#include <variant>
#include <any>

#include "result.hpp"
#include "device.hpp"

namespace ff {

struct PluginInfo {
    std::string file;
    DeviceInfo info;

    std::map<std::string, std::any> extendedData;
};

class FF_DEVICE_API Plugin {
public:
    const PluginInfo& GetInfo() const  {
        return info_;
    }
    IDevice* GetDevice() const {
        return device_;
    }

    static Result<std::unique_ptr<Plugin>> Create(std::string pluginFile);

private:
    explicit Plugin (PluginInfo info, IDevice* device, std::unique_ptr<QPluginLoader> loader)
        : info_(info), device_(device), loader_(std::move(loader)) {}

    PluginInfo info_;

    IDevice* device_;
    std::unique_ptr<QPluginLoader> loader_;
};

class FF_DEVICE_API PluginManager {
public:
    PluginManager() {}

    Result<std::list<PluginInfo>> ScanDirectory(std::string directory);

    Result<std::list<PluginInfo>> GetScanInfo() const ;
    Result<Plugin*> GetPlugin(std::string file) const ;
    Result<IDevice*> GetDevice(std::string file) const ;

private:
    std::map<std::string, std::unique_ptr<Plugin>> plugin_map_;
};

} // namespace ff

#endif // PLUGIN_MANAGER_H
