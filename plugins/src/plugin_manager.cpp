

#include "plugin_manager.h"

namespace ff {
Error makePluginError(ErrorCode code, const char *message) {
    return MakeError(code, message, "PluginCatalog");
}

Result<std::unique_ptr<Plugin>> Plugin::Create(std::string pluginFile) {
    const QFileInfo fileInfo(QString::fromStdString(pluginFile));
    if (!fileInfo.exists()) {
        return makePluginError(ErrorCode::FileNotFound, "File not found");
    }
    const auto filePath = fileInfo.canonicalFilePath();
    auto loader = std::make_unique<QPluginLoader>(filePath);
    if (!loader) {
        return makePluginError(ErrorCode::FileNotFound, "create plugin loader failed.");
    }
    auto instance = loader->instance();
    if (!instance) {
        return makePluginError(ErrorCode::AcquisitionFailed, loader->errorString().toStdString().c_str());
    }    
    if (instance->thread() != QThread::currentThread()) {
        loader->unload();
        return makePluginError(ErrorCode::DeviceBusy, "Plugin already loaded in the other thread..");
    }
    IDevice* device = qobject_cast<IDevice*>(instance);
    if (!device) {
        loader->unload();
        return makePluginError(ErrorCode::UnsupportedFormat, "Plugin does not implement IDevice interface.");
    }
    std::map<std::string, std::any> extendedData;
    for (const auto& key : {"IID", "Serial"}) {
        std::string value = loader->metaData().value(key).toString().toStdString();
        if (value.empty()) {
            continue;
        }
        extendedData[key] = value;
    }
    return std::unique_ptr<Plugin>(new Plugin(
        PluginInfo{pluginFile, device->Info(), extendedData}, std::move(device), std::move(loader)));
}

Result<std::list<PluginInfo>> PluginManager::ScanDirectory(std::string dir) {
    const QDir directory(QString::fromStdString(dir));
    if (!directory.exists()) {
        return makePluginError(ErrorCode::FileNotFound, "Directory does not exist");
    }

    const auto entries = directory.entryInfoList({"*.dll", "*.so", "*.dylib"}, QDir::Files, QDir::Name);
    for (const auto& file : entries) {
        std::string filePath = file.canonicalFilePath().toStdString();
        if (auto iter = plugin_map_.find(filePath); iter != plugin_map_.end()) {
            continue;
        }

        auto plugin = Plugin::Create(filePath);
        if (plugin) {
            plugin_map_[filePath] = std::move(plugin.GetValue());
        }
    }
    return GetScanInfo();
}

Result<std::list<PluginInfo>> PluginManager::GetScanInfo() const {
    std::list<PluginInfo> scanInfo;
    for (auto& [file, plugin] : plugin_map_) {
        scanInfo.push_back(plugin->GetInfo());
    }
    return scanInfo;
}

Result<Plugin*> PluginManager::GetPlugin(std::string file) const {
    if (auto iter = plugin_map_.find(file); iter != plugin_map_.end()) {
        return iter->second.get();
    } else {
        return makePluginError(ErrorCode::FileNotFound, "Plugin not found, please rescan directory.");
    }
}

Result<IDevice*> PluginManager::GetDevice(std::string file) const {
    if (auto iter = plugin_map_.find(file); iter != plugin_map_.end()) {
        return iter->second->GetDevice();
    } else {
        return makePluginError(ErrorCode::FileNotFound, "Plugin not found, please rescan directory.");
    }
}

} // namespace ff
