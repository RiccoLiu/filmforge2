#include "device.hpp"

#include <algorithm>

class TestCamera final : public ff::IDevice {
    Q_OBJECT
    Q_INTERFACES(ff::IDevice)
    Q_PLUGIN_METADATA(IID FF_DEVICE_IID)

public:
    const ff::DeviceInfo &Info() const override { return info_; }

    QList<ff::DeviceParam> Parameters() const override {
        return {
            {"Exposure", {}, {}, {}, ff::ParamType::Integer, exposure_, 1, 100, {}, false},
            {"WidthMax", {}, {}, {}, ff::ParamType::Integer, 8, {}, {}, {}, true}
        };
    }

    ff::Status SetParameter(const QString &key, const QVariant &value) override {
        increment("writes");
        if (key != "Exposure" || property("rejectWrite").toBool())
            return failure("测试参数写入失败");
        exposure_ = std::clamp(value.toInt(), 1, 100);
        return ff::OK();
    }

    ff::Status Open(const QString &) override {
        return property("rejectOpen").toBool() ? failure("测试连接失败") : ff::OK();
    }

    ff::Status Close() override {
        increment("closes");
        return ff::OK();
    }

    ff::Status Start(std::uint64_t runId) override {
        runId_ = runId;
        exposure_ = 75;
        increment("starts");
        return ff::OK();
    }

    ff::Status Stop() override {
        increment("stops");
        return ff::OK();
    }

    Q_INVOKABLE void publishFrame() {
        emit frameReady(ff::Frame::Acquire(8, 8, ff::PixelFormat::RGB8));
    }
    Q_INVOKABLE void finishStop() { emit acquisitionStopped(runId_); }
    Q_INVOKABLE void finishOldStop() { emit acquisitionStopped(runId_ - 1); }
    Q_INVOKABLE void failCapture() {
        emit errorOccurred(ff::MakeError(ff::ErrorCode::AcquisitionFailed, "模拟采集故障"));
    }

private:
    void increment(const char *counter) {
        setProperty(counter, property(counter).toInt() + 1);
    }
    static ff::Status failure(const char *message) {
        return ff::Status::Failure(ff::MakeError(ff::ErrorCode::AcquisitionFailed, message));
    }

    const ff::DeviceInfo info_{"ff.test_camera", {}, {}, {}};
    quint64 runId_ = 0;
    int exposure_ = 50;
};

#include "ff_test_camera.moc"
