# QtV8网络工具

+ 使用v8引擎嵌入QT程序实现
+ 封装js实现网络操作接口

## 使用 xmake 构建 (新增)

项目已新增 `xmake.lua`，可通过 `xmake` 构建。

### 依赖

- Qt 6 (建议与原 CMake 配置一致，例如 `6.9.1 clang2022_64_static`)
- 已编译好的 V8（项目原来依赖 `V8_SRC_DIR/out/clang_lib_x64_release/obj/v8_monolith.lib`）

### 快速开始

```sh
# 配置（按需调整路径）
xmake f --v8_src_dir=E:/src/v8_13.0.245.18/v8 --qt_dir=D:/Qt/6.9.1/clang2022_64_static

# 构建
xmake

# 运行
xmake run
```
