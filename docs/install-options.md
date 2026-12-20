# 安装与 CMake 选项

只消费标准接口时链接 `forge::std`，需要 Forge 扩展时链接 `forge::forge`。先设置 `CMAKE_CXX_STANDARD`，再引入 Forge，使 probe 与最终编译采用相同语言模式。

```sh
cmake -S . -B build/package -DCMAKE_CXX_STANDARD=26 -DFORGE_ENABLE_INSTALL=ON -DFORGE_BUILD_TESTS=OFF -DFORGE_BUILD_EXAMPLES=OFF
cmake --install build/package --prefix /tmp/ccforge-install
```

只发布标准接口时，配置加上 `-DFORGE_ENABLE_EXTENSIONS=OFF`，并使用新的安装前缀。
该安装不复制扩展头文件。消费者仍能使用 `forge::std` 和[可选的并行调度后端](backports/execution.md#选择并行调度后端)，显式要求
`FORGE_ENABLE_EXTENSIONS=ON` 会报告扩展头文件缺失。

要打包[可复用的配方](../recipes/README.md)，在上面的配置命令中加 `-DFORGE_INSTALL_RECIPES=ON`，
并保留扩展。下游用 `target_link_libraries(myapp PRIVATE forge::recipes)` 即可同时获得配方、扩展和标准头。
配方安装在单独的包含目录，默认位于 `share/ccforge/recipes/include`。只链接 `forge::forge` 的目标不会看到它。
下游可用 `if(TARGET forge::recipes)` 判断安装包是否提供配方。直接使用完整源码树时，开启扩展即可使用该目标。

从仍提供旧版 `unique_resource` 包装头的 Forge 版本升级时，请先清理现有安装前缀，
或使用新的安装前缀。覆盖安装会留下旧版 Forge 的 `memory` 和 `experimental/` 头文件。
迁移方式见 [Unique resource](forge-utilities.md#unique-resource)。

```cmake
set(CMAKE_CXX_STANDARD 26)
find_package(CCForge CONFIG REQUIRED)
target_link_libraries(myapp PRIVATE forge::std)
```

通过 `CMAKE_PREFIX_PATH` 指向安装前缀。消费者不需要 GoogleTest；开发测试需要先初始化 `3rdparty/googletest`。

需要回移时，安装包从 CMake 3.23 起将 `forge::std` 的回移目录设为普通头文件搜索路径，
使其与源码方式一样排在 Zig 自带的 libc++ 等系统目录之前。
若在 CMake 3.20–3.22 下使用 Zig，可在消费目标上设置
[`NO_SYSTEM_FROM_IMPORTED`](https://cmake.org/cmake/help/latest/prop_tgt/NO_SYSTEM_FROM_IMPORTED.html) 为 `ON`。

安装包在 consumer 配置时重新运行 probe。`find_package` 前未设置
`CMAKE_CXX_STANDARD` 会报告 `CC Forge requires an explicit CMAKE_CXX_STANDARD`；
接收 `forge::forge` / `forge::std` 编译要求的 C++ translation unit，其有效语言模式
与 probe 不一致时会在编译阶段报告 `CC Forge language standard mismatch`，列出两个
语言阶段与 probe 请求的标准，并提示修复设置。compile features 提升后与 probe 一致的
target 可以正常编译；仅通过 PRIVATE library 依赖、未接收 Forge 编译要求的 consumer
可使用其他标准。检查头在 consumer build tree 生成，适用于单配置与多配置 generator。
同一次 configure 中重复查找或引入 Forge 时，标准、force flags 和其他配置输入必须
一致（包括 deployment target、自定义 try-compile platform variables 和头文件搜索环境），
否则报告 `CC Forge configuration changed after first inclusion` 并列出变化项与前后值。
fingerprint 同时记录 toolchain 与 probe 头文件内容摘要，路径不变的内容变更也会触发冲突。
强制包含校验头对 C translation unit 完全无效。检查机制与源码消费一致，详见 [native handoff](native-handoff.md)。

| 选项 | 用途 |
| --- | --- |
| `FORGE_ENABLE_INSTALL` | 生成安装规则与 CMake package |
| `FORGE_ENABLE_EXTENSIONS` | 有 `include/forge` 时默认 ON。OFF 时省去 `forge::forge`、`forge::recipes`、平台 IO 探测以及扩展头安装 |
| `FORGE_INSTALL_RECIPES` | 默认 OFF。ON 时随扩展安装配方头文件，由打包方设置 |
| `FORGE_INSTALL_CMAKEDIR` | package config 与 probe 的安装目录 |
| `FORGE_INSTALL_BACKPORTDIR` | backport headers 的安装目录 |
| `FORGE_ENABLE_FORGE_RUNTIME` | 仅控制 runtime 示例，不控制头文件或 runtime 测试 |
| `FORGE_ENABLE_FORGE_RESOURCE_POLICY` | 控制资源策略示例与相应测试 |
| `FORGE_ENABLE_FORGE_IO` | AUTO/ON/OFF，按目标平台选择 [epoll、kqueue 或 IOCP](forge-io.md#平台与-gate) |
| `FORGE_ENABLE_FORGE_IO_URING` | AUTO/ON/OFF，独立启用 Linux io_uring |

强制 `FORGE_FORCE_*_BACKPORT` 开关只用于诊断，会绕过原生检测并带来 ODR 风险，列表见 [native handoff](native-handoff.md)。测试组的 `FORGE_TEST_ENABLE_*` 与验证流程见[测试说明](testing.md)。打包应关闭测试和示例，避免开发依赖进入消费者配置。

## 维护 CMake 时从哪里入手

| 要改的行为 | 入口 |
| --- | --- |
| 下游引入方式、标准头目标、可选并行调度后端 | [forge.cmake](../forge.cmake) |
| 重复引入的配置一致性、编译语言校验、头文件目标的创建 | [ForgeConfiguration.cmake](../cmake/ForgeConfiguration.cmake) |
| 原生实现与回移之间的选择 | [探测入口](../cmake/ForgeBackportProbes.cmake)负责汇总，[各设施的探针](../cmake/probes/)负责判断。模块清单和缓存输入由[指纹模块](../cmake/ForgeProbeFingerprint.cmake)共用 |
| 扩展目标、配方目标和平台 IO 后端 | [ForgeExtensions.cmake](../cmake/ForgeExtensions.cmake) |
| 示例的构建条件、依赖和冒烟测试 | [示例注册](../example/CMakeLists.txt)和[测试依赖选择](../test/TestOwner.cmake) |
| 打包路径和迁移安装前缀 | [顶层安装规则](../CMakeLists.txt)和[包配置模板](../cmake/CCForgeConfig.cmake.in) |

修改探针时，先核对[原生让位规则](native-handoff.md)和[对应的测试](testing.md)。
即使输入不变，部分检查也会重新运行，特别是上一次编译失败的检查和需要重新链接的探针。

## 版本策略

当前版本为 `0.1.0`，仍处于 1.0 之前的开发期；minor 版本变化可能破坏源码兼容性，不承诺跨 minor 兼容。生成的 package version 使用 `SameMinorVersion`：同 major、同 minor 且已安装版本不低于请求版本才兼容。项目尚无发布 tag，当前使用应固定提交。
Backport 跟随 C++ 工作草案，在首次发布前可能直接移除名称而不另行通知。
