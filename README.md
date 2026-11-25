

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
