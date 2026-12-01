

# FileForge


## 编译&运行

```
cmake -S . -B build -G "Visual Studio 17 2022" `
    -DCMAKE_TOOLCHAIN_FILE="E:/LC/work/project/vcpkg/scripts/buildsystems/vcpkg.cmake" `
    -DVCPKG_TARGET_TRIPLET=x64-windows `
    -DVCPKG_INSTALLED_DIR="build/deps" `
    -DVCPKG_MANIFEST_FEATURES="cv;desktop"
cmake --build build --config Debug
ctest --test-dir build -C Debug
```

# TODO：

1. QSetting 保存历史配置
2. 自适应窗宽窗位 & 反转亮度等功能

| 优先级 | 工作 | 验收目标 |
|---|---|---|
| P0 | 海康实机回归 | 覆盖反复启停、长曝光下停止、采集中拔线和重连，核对界面与相机状态一致 |
| P1 | 将取帧移出 GUI 线程 | 高帧率或长曝光时界面仍可响应；预览只消费最新帧，并记录丢帧数 |
| P2 | 完善参数控件和配置保存 | 按设备的范围、步长和只读属性生成控件，减少整表读取，用 `QSettings` 保存常用配置 |
| P2 | 接通图像显示控件和部署验证 | 实现 Mono12/16 窗宽窗位、反转和自适应显示，并在干净的 Windows 环境验证 Qt 和 MVS 依赖 |
