

## QT

### 插件

```
Q_DECLARE_INTERFACE(ff::IDevice, "org.filmforge.IDevice/1.0")
```

```
class HikCamera final : public IDevice {
    Q_OBJECT
    Q_INTERFACES(ff::IDevice)
    Q_PLUGIN_METADATA(IID "org.filmforge.IDevice/1.0" FILE "HikCamera.json")

public:
    HikCamera();
}
```
``` HikCamera.json
{"IID":"org.filmforge.IDevice/1.0","className":"HikCamera","version":"1.0.0", "author":"lc"}
```


Q_DECLARE_INTERFACE

Q_OBJECT
作用：在类中启用 Qt 元对象系统（由 moc 生成 moc_HikCamera.cpp）。

具体带来：

支持 signals / slots（QTimer、跨线程 invokeMethod 等都要它）
生成 staticMetaObject、metaObject()、qt_metacast()、qt_metacall()
支持运行时类型转换 qobject_cast<T*>
支持 QObject::tr() 国际化
对插件来说，qobject_cast 是能否把 QObject* 转成 ff::IDevice* 的前提，而这个转换又依赖下面两个宏。

Q_OBJECT 必须写在类体第一行（访问修饰符之前），一个类只能出现一次。



Q_INTERFACES(ff::IDevice)
作用：告诉 Qt 元对象系统“这个类实现了 ff::IDevice 接口”。

它不是继承声明（HikCamera 已经通过 : public IDevice 继承了），而是注册信息：

让 qt_metacast("ff::IDevice") 能返回正确的接口指针
从而让宿主能安全执行：
cpp
QObject *obj = loader.instance();
auto *dev = qobject_cast<ff::IDevice *>(obj);  // 依赖 Q_INTERFACES 才能成功
这里有个隐含前提：device.hpp 里必须对接口做过声明，并且 IID 字符串要一致：

cpp
Q_DECLARE_INTERFACE(ff::IDevice, "org.filmforge.IDevice/1.0")
只有当 Q_DECLARE_INTERFACE 的 IID 和 Q_PLUGIN_METADATA 的 IID 一致时，qobject_cast 校验才会通过。否则 obj 非空、dev 却是 nullptr，表现就是“插件加载成功但实例化失败”。





QPluginLoader loader("ff_hik_camera.dll");

1. loader.metaData()       → 读 IID + JSON（来自 Q_PLUGIN_METADATA）
   └─ 校验 IID == "org.filmforge.IDevice/1.0"？不匹配则拒绝

2. loader.instance()       → 调用插件里的工厂函数，new 出 HikCamera
   └─ 返回 QObject*（依赖 Q_OBJECT 的元对象）

3. qobject_cast<ff::IDevice*>(obj)
   └─ 走 qt_metacast("ff::IDevice")
   └─ 依赖 Q_INTERFACES 注册的接口表 → 成功返回接口指针

4. dev->Open(uri) / dev->Start(runId) / dev->Parameters()
   └─ 通过纯虚函数多态调用



Q_INTERFACES
