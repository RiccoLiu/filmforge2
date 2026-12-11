#include "device.hpp"

#include <QFile>
#include <QSemaphore>
#include <QThread>

#include <algorithm>

class TestCamera final : public ff::IDevice {
    Q_OBJECT
    Q_INTERFACES(ff::IDevice)
    Q_PLUGIN_METADATA(IID FF_DEVICE_IID)

public:
    TestCamera() { checkThread(); }
    ~TestCamera() override { checkThread(); }

    const ff::DeviceInfo &Info() const override {
        checkThread();
        return info_;
    }

    QList<ff::DeviceParam> Parameters() const override {
        checkThread();
        return {
            {"Exposure", {}, {}, {}, ff::ParamType::Integer, exposure_, 1, 100, {}, false},
            {"WidthMax", {}, {}, {}, ff::ParamType::Integer, 8, {}, {}, {}, true}
        };
    }

    ff::Status SetParameter(const QString &key, const QVariant &value) override {
        checkThread();
        increment("writes");
        if (key != "Exposure" || property("rejectWrite").toBool())
            return failure("测试参数写入失败");
        exposure_ = std::clamp(value.toInt(), 1, 100);
        return ff::OK();
    }

    ff::Status Open(const QString &) override {
        checkThread();
        return property("rejectOpen").toBool() ? failure("测试连接失败") : ff::OK();
    }

    ff::Status Close() override {
        checkThread();
        increment("closes");
        if (property("verifyClose").toBool()) {
            QFile marker(qEnvironmentVariable("FILMFORGE_TEST_DATA") + "/camera-closed");
            if (!marker.open(QIODevice::WriteOnly))
                return failure("测试关闭标记写入失败");
        }
        return ff::OK();
    }

    ff::Status Start(std::uint64_t runId) override {
        checkThread();
        if (auto *gate = static_cast<QSemaphore *>(property("startGate").value<void *>())) {
            auto *entered = static_cast<QSemaphore *>(property("startEntered").value<void *>());
            setProperty("startGate", {});
            setProperty("startEntered", {});
            entered->release();
            if (!gate->tryAcquire(1, 5000))
                return failure("测试启动等待超时");
        }
        runId_ = runId;
        exposure_ = 75;
        increment("starts");
        return ff::OK();
    }

    ff::Status Stop() override {
        checkThread();
        increment("stops");
        return ff::OK();
    }

    Q_INVOKABLE void publishFrame() {
        publishColor(0);
    }
    Q_INVOKABLE void publishBurst() {
        for (int i = 0; i < 100; ++i)
            publishFrame();
        publishColor(1);
    }
    Q_INVOKABLE void finishStop() { emit acquisitionStopped(runId_); }
    Q_INVOKABLE void finishOldStop() { emit acquisitionStopped(runId_ - 1); }
    Q_INVOKABLE void failCapture() {
        emit errorOccurred(ff::MakeError(ff::ErrorCode::AcquisitionFailed, "模拟采集故障"));
    }

private:
    static void checkThread() {
        if (QThread::isMainThread())
            qFatal("Camera plugin accessed on the GUI thread");
    }
    void publishColor(int channel) {
        checkThread();
        auto frame = ff::Frame::Acquire(8, 8, ff::PixelFormat::RGB8);
        for (std::size_t offset = channel; offset < frame->ByteSize(); offset += 3)
            frame->Data()[offset] = 255;
        emit frameReady(std::move(frame));
    }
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
