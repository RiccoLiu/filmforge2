#include "hik_camera.h"

#include <cstring>

namespace ff {

static const struct DeviceParam kDeviceParamList[] = {
    {"ExposureTime", "ExposureTimeUs", "µs", "Exposure Time", ParamType::Real, 0.0f, 0.0f, 0.0f, {}, false},
    {"Gain", "GainDb", "DB", "Gain", ParamType::Real, 0.0f, 0.0f, 0.0f, {}, false},
    {"ResultingFrameRate", "fps", " ", "Frames Per Second", ParamType::Real, 0.0f, 0.0f, 0.0f, {}, true},
    {"Width", "Width", "Px", "Image Width", ParamType::Integer, 0, 0, 0, {}, false},
    {"Height", "Height", "Px", "Image Height", ParamType::Integer, 0, 0, 0, {}, false},
    {"WidthMax", "WidthMax", "Px", "Max Image Width", ParamType::Integer, 0, 0, 0, {}, true},
    {"HeightMax", "HeightMax", "Px", "Max Image Height", ParamType::Integer, 0, 0, 0, {}, true}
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

HikCamera::~HikCamera() {
    Close();
}

Status HikCamera::SetParameter(const QString &key, const QVariant &value) {
    auto params = Parameters();
    auto node = std::find_if(params.begin(), params.end(), [&](const auto &p) { return p.key == key; });
    if (node == params.end()) {
        return Status::Failure({ErrorCode::OutOfRange, "相机参数无效", key.toStdString()});
    }
    if (node->readOnly) {
        return Status::Failure(MakeError(ErrorCode::InvalidArgument, "相机参数只读", key.toStdString()));
    }

    if (node->type == ParamType::Integer) {
        bool ok = false;
        const qint64 min = node->minimum.toLongLong();
        const qint64 max = node->maximum.toLongLong();
        qint64 number = value.toLongLong(&ok);
        if (!ok) {
            const double input = value.toDouble(&ok);
            if (!ok || !std::isfinite(input)) {
                return Status::Failure({ErrorCode::InvalidArgument, "相机参数类型错误", key.toStdString()});
            }
            if (input <= static_cast<double>(min))
                number = min;
            else if (input >= static_cast<double>(max))
                number = max;
            else
                number = static_cast<qint64>(input);
        }
        number = std::clamp(number, min, max);

        const int status = MV_CC_SetIntValueEx(handle_, node->key.toStdString().c_str(), number);
        if (status != MV_OK) {
            return Status::Failure(MakeError(ErrorCode::AcquisitionFailed, key.toStdString() + " 写入", info_.id));
        }
    } else if (node->type == ParamType::Real) {
        bool ok = false;
        double number = value.toDouble(&ok);
        if (!ok || !std::isfinite(number)) {
            return Status::Failure({ErrorCode::InvalidArgument, "相机参数类型错误", key.toStdString()});
        }
        double max = node->maximum.toDouble();
        double min = node->minimum.toDouble();
        
        number = std::clamp(number, min, max);

        // ExposureTime/Gain 是浮点节点，必须用 SetFloatValue，SetIntValue 会失败
        const int status = MV_CC_SetFloatValue(handle_, node->key.toStdString().c_str(), static_cast<float>(number));
        if (status != MV_OK) {
            return Status::Failure(MakeError(ErrorCode::AcquisitionFailed, key.toStdString() + " 写入", info_.id));
        }
    } else {
        return Status::Failure(MakeError(ErrorCode::InvalidArgument, "不支持的相机参数类型", key.toStdString()));
    }

    RefreshFrameTimeout(); // 参数可能影响帧周期（曝光/带宽），写入成功后重算看门狗超时
    return OK();
}

Status HikCamera::Open(const QString &uri) {
    if (opened_) {
        return Status::Failure(MakeError(ErrorCode::DeviceBusy, "相机句柄仍处于打开状态", info_.id));
    }
    if (handle_) {
        const auto status = Close();
        if (!status)
            return status;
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

    return OK();
}

QList<DeviceParam> HikCamera::Parameters() const {
    QList<DeviceParam> params;
    if (!opened_)
        return params;
    for (const auto &param : kDeviceParamList) {
        if (param.type == ParamType::Real) {
            MVCC_FLOATVALUE range{};
            if (MV_CC_GetFloatValue(handle_, param.key.toStdString().c_str(), &range) == MV_OK) {
                DeviceParam device_param = param;
                device_param.value = range.fCurValue;
                device_param.maximum = range.fMax;
                device_param.minimum = range.fMin;

                params.emplace_back(device_param);
            }
        } else if (param.type == ParamType::Integer) {
            MVCC_INTVALUE_EX range{};
            if (MV_CC_GetIntValueEx(handle_, param.key.toStdString().c_str(), &range) == MV_OK) {
                DeviceParam device_param = param;
                device_param.value = range.nCurValue;
                device_param.maximum = range.nMax;
                device_param.minimum = range.nMin;
                params.emplace_back(device_param);
            }
        }
    }

    return params;
}

Status HikCamera::Close() {
    StopGrabbing();
    if (opened_ && MV_CC_CloseDevice(handle_) == MV_OK)
        opened_ = grabbing_ = false;
    if (handle_) {
        const int status = MV_CC_DestroyHandle(handle_);
        if (status != MV_OK) {
            return Status::Failure(MakeError(ErrorCode::AcquisitionFailed,
                "释放相机句柄失败 (MVS " + std::to_string(status) + ")", info_.id));
        }
    }

    handle_ = nullptr;
    opened_ = grabbing_ = false;
    return OK();
}

// 帧周期 = max(曝光时间, 1/实际可达帧率)，×2 容忍单帧抖动/丢帧，3s 底数兜底
void HikCamera::RefreshFrameTimeout() {
    double exposure_s = 0.0;
    MVCC_FLOATVALUE value{};
    if (MV_CC_GetFloatValue(handle_, "ExposureTime", &value) == MV_OK)
        exposure_s = std::max(0.0, static_cast<double>(value.fCurValue) / 1e6);

    double fps = 0.0;
    if (MV_CC_GetFloatValue(handle_, "ResultingFrameRate", &value) == MV_OK)
        fps = std::max(0.0, static_cast<double>(value.fCurValue));

    const double period = std::max(exposure_s, fps > 0.0 ? 1.0 / fps : 0.0);
    frameTimeout_ = std::chrono::duration<double>(3.0 + 2.0 * period);
}

Status HikCamera::Start(std::uint64_t runId) {
    if (!opened_) {
        return Status::Failure(MakeError(ErrorCode::DeviceNotConnected, "相机未打开", info_.id));
    }
    if (grabbing_ || stopPending_) {
        return Status::Failure(MakeError(ErrorCode::DeviceBusy, "相机正在采集或停止中", info_.id));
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

    RefreshFrameTimeout();
    lastFrame_ = std::chrono::steady_clock::now();

    timer_.start(1);
    return OK();
}

Status HikCamera::Stop() {
    if (stopPending_)
        return OK();
    timer_.stop();
    stopPending_ = true;
    QMetaObject::invokeMethod(this, [this, runId = run_] {
        if (stopPending_ && runId == run_)
            Finish();
    }, Qt::QueuedConnection);

    return OK();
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
    else
        emit acquisitionStopped(run_);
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
    return Result<FramePtr>::Success(nullptr); // 宽限期内本轮无帧，继续等下一轮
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
        if (!frame)
            return; // 宽限期内没取到帧，不更新 lastFrame_、不发通知
        lastFrame_ = std::chrono::steady_clock::now();
        emit frameReady(frame);
    }
    catch (const std::exception &e)
    {
        Finish(Error{ErrorCode::AcquisitionFailed, e.what(), info_.id});
    }
}

} // namespace ff
