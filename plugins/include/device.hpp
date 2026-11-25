#pragma once

#include <QObject>
#include <QVariant>
#include <QString>
#include <QtPlugin>

#include "result.hpp"
#include "frame.hpp"
#include "state_machine.hpp"

namespace ff {

#ifdef FF_API_BUILD
#define FF_DEVICE_API Q_DECL_EXPORT
#else
#define FF_DEVICE_API Q_DECL_IMPORT
#endif


enum class ParamType : std::uint8_t {
    Integer = 0, Real, Boolean, Enum, Text, Command
};

struct DeviceParam {
    QString     key;           // GenICam-like name, e.g. "ExposureTimeUs"
    QString     displayName;
    QString     unit;           // "µs"、"°C"、"%"
    QString     description;
    ParamType   type = ParamType::Real;
    QVariant    value;
    QVariant    minimum;
    QVariant    maximum;
    QStringList options;       // only for Enum
    bool        readOnly = false;
};

struct DeviceInfo {
    std::string id;
    std::string vendor;
    std::string model;
    std::string serial;
};

class FF_DEVICE_API IDevice : public QObject
{
    Q_OBJECT
  public:
    using QObject::QObject;
    ~IDevice() override = default;

    virtual const DeviceInfo& Info() const = 0;
    virtual const QList<DeviceParam>& Parameters() const = 0;

    virtual Status SetParameter(const QString &key, const QVariant &value) = 0;
    virtual Status Open(const QString &uri) = 0;
    virtual Status Close() = 0;
    virtual Status Start(std::uint64_t runId) = 0;
    virtual Status Stop() = 0; // 必须可重入、非阻塞
    virtual StateMachine& State() = 0;

  Q_SIGNALS:
    void frameReady(ff::FramePtr frame);
    void stateChanged(ff::DeviceState state);
    void errorOccurred(ff::Error error);
    void progress(int percent);
};

} // namespace ff

Q_DECLARE_INTERFACE(ff::IDevice, "org.filmforge.IDevice/1.0")
