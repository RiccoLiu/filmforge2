# Logger 测试记录

- 环境：Linux，GCC 14.2.0，CMake 3.31.6。
- Release 构建：成功。
- CTest：1 个测试可执行文件，内部 11 组测试全部通过。
- Release 重复执行：`ctest --repeat until-fail:30`，30 轮全部通过。
- Debug + AddressSanitizer + UndefinedBehaviorSanitizer：构建成功，11 组测试一次全部通过，未报告相关错误。
- 尚未在 Windows/MSVC 实机验证；未进行 ThreadSanitizer、长期运行、磁盘故障注入或性能基准测试。

复现：

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
ctest --test-dir build -C Release --repeat until-fail:30 --output-on-failure
```

GCC/Clang sanitizer 构建：

```sh
cmake -S . -B build-san -DCMAKE_BUILD_TYPE=Debug \
  '-DCMAKE_CXX_FLAGS=-fsanitize=address,undefined -fno-omit-frame-pointer' \
  '-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined'
cmake --build build-san
ctest --test-dir build-san --output-on-failure
```
