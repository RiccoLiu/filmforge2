#include "hik_camera.h"

#include <cstring>

namespace ff {

static const struct DeviceParam kDeviceParamList[] = {
    {"ExposureTime", "ExposureTimeUs", "µs", "Exposure Time", ParamType::Real, 0.0f, 0.0f, 0.0f, {}, false},
    {"Gain", "GainDb", "dB", "Gain", ParamType::Real, 0.0f, 0.0f, 0.0f, {}, false},
    {"ResultingFrameRate", "fps", " ", "Frames Per Second", ParamType::Real, 0.0f, 0.0f, 0.0f, {}, false},
    {"Width", "Width", "px", "Image Width", ParamType::Integer, 0, 0, 0, {}, false},
    {"Height", "Height", "px", "Image Height", ParamType::Integer, 0, 0, 0, {}, false},
    {"WidthMax", "WidthMax", "px", "Max Image Width", ParamType::Integer, 0, 0, 0, {}, false},
    {"HeightMax", "HeightMax", "px", "Max Image Height", ParamType::Integer, 0, 0, 0, {}, false}
};

template <size_t N> QString serialText(const unsigned char (&value)[N]) {
    return QString::fromLatin1(reinterpret_cast<const char *>(value), std::find(value, value + N, 0) - value);
}

QString serialNumber(const MV_CC_DEVICE_INFO &info) {
    if (info.nTLayerType == MV_GIGE_DEVICE)
        return serialText(info.SpecialInfo.stGigEInfo.chSerialNumber);
    return serialText(info.SpecialInfo.stUsb3VInfo.chSerialNumber);
}

PixelFormat ToPixFmt(const MvGvspPixelType& fmt) {
    PixelFormat pix_format = PixelFormat::None;
    switch (fmt) {
    case MvGvspPixelType::PixelType_Gvsp_Mono8:         pix_format = PixelFormat::Mono8;   break;
    case MvGvspPixelType::PixelType_Gvsp_Mono12:        pix_format = PixelFormat::Mono12;  break; // PixelType_Gvsp_Mono12_Packed: 紧凑布局
    case MvGvspPixelType::PixelType_Gvsp_Mono16:        pix_format = PixelFormat::Mono16;  break; 
    case MvGvspPixelType::PixelType_Gvsp_RGB8_Packed:   pix_format = PixelFormat::RGB8;    break; // PixelType_Gvsp_RGB8_Planar: R、G、B三通道分别存储
    default:                                            pix_format = PixelFormat::None;    break;           
    }
    return pix_format;
}

struct ImageBuffer
{
    void *handle;
    MV_FRAME_OUT frame{};
    bool acquired = false;

    ~ImageBuffer()
    {
        if (acquired)
            MV_CC_FreeImageBuffer(handle, &frame);
    }
};

HikCamera::HikCamera() {
    info_ = ff::DeviceInfo{"ff.hik_camera", "Hikvision", "GenICam device", ""};

    connect(&timer_, &QTimer::timeout, this, &HikCamera::Capture);
}

Status HikCamera::SetParameter(const QString &key, const QVariant &value) {

    if (fsm_.State() != DeviceState::Idle)
        return Status::Failure({ErrorCode::DeviceBusy, "相机未就绪", "ff.hik_camera"});

    auto node = std::find_if(device_param_list_.begin(), device_param_list_.end(), [&](const auto &p) { return p.key == key; });
    if (node == device_param_list_.end()) {
        return Status::Failure({ErrorCode::OutOfRange, "相机参数无效", key.toStdString()});
    }
    if (node->readOnly) {
        return OK();
    }

    if (node->type == ParamType::Integer) {
        bool ok = false;
        int number = value.toInt(&ok);
        if (!ok) {
            number = static_cast<int>(value.toDouble(&ok));
            if (!ok) {
                return Status::Failure({ErrorCode::InvalidArgument, "相机参数类型错误", key.toStdString()});
            }
        }
        int max = node->maximum.toInt();
        int min = node->minimum.toInt();
        
        number = std::clamp(number, min, max);

        const int status = MV_CC_SetIntValue(handle_, node->key.toStdString().c_str(), number);
        if (status != MV_OK) {
            return Status::Failure(MakeError(ErrorCode::AcquisitionFailed, key.toStdString() + " 写入", info_.id));
        }
    } else if (node->type == ParamType::Real) {
        bool ok = false;
        double number = value.toDouble(&ok);
        if (!ok) {
            number = static_cast<double>(value.toInt(&ok));
            if (!ok) {
                return Status::Failure({ErrorCode::InvalidArgument, "相机参数类型错误", key.toStdString()});
            }
        }
        double max = node->maximum.toDouble();
        double min = node->minimum.toDouble();
        
        number = std::clamp(number, min, max);

        const int status = MV_CC_SetIntValue(handle_, node->key.toStdString().c_str(), number);
        if (status != MV_OK) {
            return Status::Failure(MakeError(ErrorCode::AcquisitionFailed, key.toStdString() + " 写入", info_.id));
        }

    } else if (node->type == ParamType::Text) {
        // TODO:
    }

    return OK(); // TODO: 实现
}

Status HikCamera::Open(const QString &uri) {
    if (fsm_.State() != DeviceState::Disconnected) {
        return Status::Failure({ErrorCode::DeviceBusy, "相机已打开", info_.id}); 
    }

    MV_CC_DEVICE_INFO_LIST devices{};
    int status = MV_CC_EnumDevices(MV_GIGE_DEVICE | MV_USB_DEVICE, &devices);
    if (status != MV_OK) {
        return Status::Failure(MakeError(ErrorCode::DeviceNotConnected, "枚举相机", info_.id));
    }
    const auto serial = uri.trimmed();
    if (serial.isEmpty() && devices.nDeviceNum > 1) {
        return Status::Failure(MakeError(ErrorCode::InvalidArgument, "发现多台海康相机，请输入相机序列号", info_.id));
    }

    const MV_CC_DEVICE_INFO *selected = nullptr;
    for (unsigned i = 0; i < devices.nDeviceNum; ++i)
        if (devices.pDeviceInfo[i] && (serial.isEmpty() || serialNumber(*devices.pDeviceInfo[i]) == serial)) {
            selected = devices.pDeviceInfo[i];
            break;
        }
    if (!selected) {
        return  Status::Failure({ErrorCode::DeviceNotConnected, "未找到匹配的 GigE 或 USB 海康相机", info_.id});
    }
    info_.serial = serialNumber(*selected).toStdString();

    status = MV_CC_CreateHandleWithoutLog(&handle_, selected);
    if (status != MV_OK) {
        Close();
        return Status::Failure(MakeError(ErrorCode::DeviceNotConnected, "创建相机句柄", info_.id));
    }
    status = MV_CC_OpenDevice(handle_);
    if (status != MV_OK) {
        Close();
        return Status::Failure(MakeError(ErrorCode::DeviceNotConnected, "打开相机", info_.id));
    }
    opened_ = true;

    for (const auto &param : kDeviceParamList) {
        if (param.readOnly) {
            continue;
        }
        if (param.type == ParamType::Real) {
            MVCC_FLOATVALUE range{};
            if (MV_CC_GetFloatValue(handle_, param.key.toStdString().c_str(), &range) == MV_OK) {
                DeviceParam device_param = param;
                device_param.value = range.fCurValue;
                device_param.maximum = range.fMax;
                device_param.minimum = range.fMin;

                device_param_list_.emplace_back(device_param);
            }
        } else if (param.type == ParamType::Integer) {
            MVCC_INTVALUE_EX range{};
            if (MV_CC_GetIntValueEx(handle_, param.key.toStdString().c_str(), &range) == MV_OK) {
                DeviceParam device_param = param;
                device_param.value = range.nCurValue;
                device_param.maximum = range.nMax;
                device_param.minimum = range.nMin;
                device_param_list_.emplace_back(device_param);
            }
        }
    }
    Status st = fsm_.Apply(DeviceEvent::Connect);
    if (st) {
        emit stateChanged(fsm_.State());
    }
    return OK();
}

Status HikCamera::Close() {
    StopGrabbing();
    if (opened_)
        MV_CC_CloseDevice(handle_);
    if (handle_)
        MV_CC_DestroyHandle(handle_);

    handle_ = nullptr;
    opened_ = grabbing_ = false;
    device_param_list_.clear();
    return OK(); // TODO: 实现
}

Status HikCamera::Start(std::uint64_t runId) {
    if (fsm_.State() != DeviceState::Idle) {
        return Status({ErrorCode::DeviceBusy, "相机未就绪", info_.id});
    }
    for (const auto &setting : {std::pair{"TriggerMode", "Off"}, std::pair{"AcquisitionMode", "Continuous"}}) {
        const int status = MV_CC_SetEnumValueByString(handle_, setting.first, setting.second);
        if (status != MV_OK) {
            return Status(MakeError(ErrorCode::AcquisitionFailed, setting.first, info_.id));
        }
    }
    const int status = MV_CC_StartGrabbing(handle_);
    if (status != MV_OK) {
        return Status(MakeError(ErrorCode::AcquisitionFailed, "开始采集", info_.id));
    }

    grabbing_ = true;
    run_ = runId;

    sequence_ = 0;
    
    MVCC_FLOATVALUE exposure{};
    MV_CC_GetFloatValue(handle_, "ExposureTime", &exposure);

    frameTimeout_ = std::chrono::duration<double>(3.0 + std::max(0.0, exposure.fCurValue / 1e6));
    lastFrame_ = std::chrono::steady_clock::now();

    Status st = fsm_.Apply(DeviceEvent::StartAcquire);
    if (st && !stopPending_) {
        timer_.start(1);
    }
    return OK(); // TODO: 实现
}

Status HikCamera::Stop() {
    if (!grabbing_ || stopPending_)
        return OK();
    timer_.stop();
    stopPending_ = true;
    QMetaObject::invokeMethod(this, [this] {
        if (stopPending_)
            Finish();
    }, Qt::QueuedConnection);

    return OK(); // 必须可重入、非阻塞。TODO: 实现
}

int HikCamera::StopGrabbing() {
    timer_.stop();
    stopPending_ = false;
    if (!grabbing_)
        return MV_OK;
    const int status = MV_CC_StopGrabbing(handle_);
    if (status == MV_OK)
        grabbing_ = false;
    return status;
}

void HikCamera::Finish(std::optional<Error> error)
{
    const int status = StopGrabbing();
    if (!error && status != MV_OK)
        error = MakeError(ErrorCode::AcquisitionFailed, "停止采集", info_.id);
    if (error)
        emit errorOccurred(*error);
    if (error) {
        fsm_.Apply(DeviceEvent::Fail);
    } else {
        fsm_.Apply(DeviceEvent::StopAcquire);

    }
}
Result<FramePtr> HikCamera::ReadFrame()
{
    ImageBuffer buffer{handle_};
    const int status = MV_CC_GetImageBuffer(handle_, &buffer.frame, 50);
    if (status == MV_OK)
    {
        buffer.acquired = true;
        return CopyFrame(handle_, buffer.frame);
    }
    if (uint32_t(status) != MV_E_NODATA)
        return Result<FramePtr>::Failure(MakeError(ErrorCode::AcquisitionFailed, "读取相机帧", info_.id));
    if (!MV_CC_IsDeviceConnected(handle_))
        return Result<FramePtr>::Failure({ErrorCode::DeviceNotConnected, "相机连接已断开", info_.id});
    if (std::chrono::steady_clock::now() - lastFrame_ >= frameTimeout_)
        return Result<FramePtr>::Failure({ErrorCode::Timeout, "等待相机帧超时", info_.id});
    return Result<FramePtr>::Failure({ErrorCode::InternalError, "读取相机帧失败", info_.id});
}

Result<FramePtr> HikCamera::CopyFrame(void *handle, const MV_FRAME_OUT &input) {
    (void)handle;

    const auto &info = input.stFrameInfo;
    const auto width = info.nExtendWidth ? info.nExtendWidth : info.nWidth;
    const auto height = info.nExtendHeight ? info.nExtendHeight : info.nHeight;
    const auto format = ToPixFmt(info.enPixelType);
    const auto bytesPerPixel = BytesPerPixel(format);
    const uint64_t pixelCount = uint64_t(width) * height;
    if (!input.pBufAddr || !pixelCount || !bytesPerPixel || info.nLostPacket ||
        pixelCount > info.nFrameLen / bytesPerPixel ||
        pixelCount > std::numeric_limits<unsigned int>::max() / 2) {
        return Result<FramePtr>::Failure({ErrorCode::AcquisitionFailed, "无效的相机帧缓冲或尺寸", info_.id});
    }

    // !！ 不支持紧凑布局，紧凑布局需要解包： MV_CC_ConvertPixelTypeEx; 
    auto frame = Frame::Acquire(width, height, format);
    if (!frame) {
        return Result<FramePtr>::Failure({ErrorCode::InternalError, "创建帧失败", info_.id});
    }

    auto* data = frame->Data();
    const auto* source = input.pBufAddr;

    memcpy(data, source, frame->ByteSize());
    return Result<FramePtr>::Success(std::move(frame));
}

void HikCamera::Capture()
{
    try
    {
        auto result = ReadFrame();
        if (!result)
        {
            Finish(result.GetError());
            return;
        }
        if (!result.HasValue())
            return;
        auto frame = result.GetValue();
        lastFrame_ = std::chrono::steady_clock::now();
        emit frameReady(frame);
    }
    catch (const std::exception &e)
    {
        Finish(Error{ErrorCode::AcquisitionFailed, e.what(), info_.id});
    }
}

} // namespace ff
