
#pragma once

#include <QTimer>
#include <MvCameraControl.h>
#include <MvErrorDefine.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <vector>

#include "device.hpp"

namespace ff {

class HikCamera final : public IDevice {
    Q_OBJECT
    Q_INTERFACES(ff::IDevice)
    Q_PLUGIN_METADATA(IID FF_DEVICE_IID FILE "HikCamera.json")

public:
    HikCamera();
    ~HikCamera() override;

    virtual Status Open(const QString &uri) override;
    virtual Status Close() override;
    virtual Status Start(std::uint64_t runId) override;
    virtual Status Stop() override;
    virtual Status SetParameter(const QString &key, const QVariant &value) override;
    virtual QList<DeviceParam> Parameters() const override;

    virtual const DeviceInfo& Info() const override {
        return info_;
    }

private:
    int StopGrabbing();
    void Finish(std::optional<Error> error = {});
    void Capture();
    void RefreshFrameTimeout();

    Result<FramePtr> ReadFrame();
    Result<FramePtr> CopyFrame(void *handle, const MV_FRAME_OUT &input);

private:
    DeviceInfo info_;

    QTimer timer_{this};
    void *handle_ = nullptr;

    bool opened_ = false;
    bool grabbing_ = false;
    bool stopPending_ = false;

    uint64_t run_ = 0;
    int sequence_ = 0;

    std::chrono::steady_clock::time_point lastFrame_;
    std::chrono::duration<double> frameTimeout_{3};
};

} // namespace ff
