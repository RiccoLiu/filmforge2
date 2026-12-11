#pragma once

#include <QMutex>
#include <QPluginLoader>

#include <memory>
#include <vector>

#include "device.hpp"

class DeviceWorker final : public QObject {
    Q_OBJECT

public:
    void scan();
    void open(qsizetype index, const QString &path);
    void close();
    void recover();
    void start(quint64 runId, bool singleFrame);
    void stop();
    void writeParameter(const QString &key, const QVariant &value, const QVariant &fallback);
    void shutdown();

    struct PreviewFrame {
        quint64 runId = 0;
        ff::FramePtr frame;
    };
    // The GUI polls this single-frame buffer. All other methods run on the device thread.
    PreviewFrame takePreviewFrame();

Q_SIGNALS:
    void scanned(const QStringList &ids, const QStringList &warnings);
    void opened(const QString &error, const QList<ff::DeviceParam> &parameters);
    void closed(const QString &error);
    void recovered(const QString &error, const QList<ff::DeviceParam> &parameters);
    void started(const QString &error, const QList<ff::DeviceParam> &parameters);
    void stopped(quint64 runId);
    void failed(const QString &error);
    void snapshotReady(quint64 runId, ff::FramePtr frame);
    void parameterWritten(const QString &error, const QVariant &before, const QVariant &after);

private:
    void receiveFrame(ff::FramePtr frame);
    void unloadPlugins();
    QVariant readParameter(const QString &key, const QVariant &fallback) const;

    std::vector<std::unique_ptr<QPluginLoader>> loaders_;
    ff::IDevice *device_ = nullptr;
    QString path_;
    quint64 attachmentId_ = 0;
    quint64 runId_ = 0;
    bool acceptingFrames_ = false;
    bool singleFrame_ = false;
    QMutex previewMutex_;
    PreviewFrame previewFrame_;
};
