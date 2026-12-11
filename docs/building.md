# 构建、安装与源码交付

本文说明 NVLD 的支持宿主、依赖、构建预设、安装布局、离线构建和常见失败诊断。目标产物始终是 **Linux x86-64 ELF64 静态 ET_EXEC**；宿主与目标是两个独立概念。

## 1. 支持矩阵

| 宿主 | 构建 | 运行测试 | 说明 |
|---|---|---|---|
| Ubuntu 24.04 x86-64 | 支持 | 支持 | 推荐；CI 和正式 benchmark 的主平台 |
| macOS 14+ arm64/x86-64 | 支持 | 结构检查 | 可生成 Linux ELF，但生成的 ELF 不能在 macOS 执行；测试会跳过执行 |
| Windows x86-64 | 未支持 | 未支持 | 需要文件事务、路径、信号、线程和宽整数适配；不要用“能配置”冒充支持 |

当前私有仓库的 CI 计划不提供 macOS runner；设置仓库变量 `NVLD_MACOS_RUNNER`（例如 `macos-14`）后才会运行 macOS 任务。默认 CI 只验证 Linux，不能据此声称 macOS 已在 CI 验证。

目标 profile 固定为 `x86_64-unknown-linux-gnu`，Runtime ABI 为 `nova-runtime-v1`，对象协议为 `nvc-nova-2.0-elf-v1`。这些值不从宿主推断，也不能通过构建选项静默改写。

## 2. 依赖

| 依赖 | 最低版本 | 用途 |
|---|---|---|
| CMake | 3.21 | 配置、构建、安装 |
| C++17 编译器 | Clang 15+ / GCC 12+ | 生产代码与测试；CI 使用 Clang |
| Python 3 | 3.9+ | 集成测试、benchmark、打包 |
| `llvm-ar` | LLVM 18 推荐 | 归档测试与 fixture |
| `llvm-nm` | LLVM 18 推荐 | 符号/ABI 检查 |
| `ld.lld` | LLVM 18 推荐 | LLD 参考检查；生产 `nvld` 不调用它 |
| `clang` / `clang++` | 支持 `--target=x86_64-unknown-linux-gnu` | 生成跨目标对象；集成测试 |

生产 `nvld` 不链接 LLVM/LLD 库，也不调用系统链接器。LLVM 工具只用于测试、fixture 和对照。

## 3. 配置与构建

```sh
# Debug：源码调试，运行全部测试
cmake --preset clang-debug
cmake --build --preset clang-debug --parallel
ctest --preset clang-debug

# Release：发布和性能测量
cmake --preset clang-release
cmake --build --preset clang-release --parallel
ctest --preset clang-release

# ASan + UBSan
cmake --preset clang-sanitize
cmake --build --preset clang-sanitize --parallel
ctest --preset clang-sanitize
```

可选：

```sh
# libFuzzer 入口（只构建，不自动跑）
cmake --preset clang-fuzz
cmake --build --preset clang-fuzz --parallel

# N1 微型基准
cmake --preset clang-bench
cmake --build --preset clang-bench --parallel
```

`BUILD_TESTING=OFF` 只构建生产程序；此时集成测试和 benchmark fixture 不可用。

## 4. 安装布局

```sh
cmake --install build/release --prefix /opt/nvld
```

默认使用 `GNUInstallDirs`：

```text
<prefix>/
  bin/
    nvld
    nvld-profile-import
    nvld-sdk-inspect
    nvld-sdk-bind
    nvld-object-bind
    nvld-compiler-link
  share/doc/nvld/
    README.md
    building.md
    releasing.md
    benchmark-report-2026-12-10.md
    assets/brand/png/           README 使用的 Nova 标识
```

`DESTDIR` 仍可用于打包：

```sh
DESTDIR=/tmp/nvld-stage cmake --install build/release --prefix /usr/local
```

安装后自检：

```sh
<prefix>/bin/nvld --capabilities
```

输出是单行 JSON，包含 `tool`、`version`、`schema`、`targets`、`abi`、`runtime` 和 `extensions`。发布包中的 `SOURCE_INFO.json` 会记录同一份 capabilities、源码提交和构建环境。

卸载只需删除安装前缀下的 `bin/nvld*` 和 `share/doc/nvld/`；NVLD 不注册服务、不写系统配置，也不会自动删除用户的缓存、map、trace 或构建目录。发布包解压即用，不要求安装到系统路径。

## 5. 源码构建与离线

- 源码构建不需要网络；依赖必须预先安装。
- 不自动下载 LLVM、GNU SDK、Runtime 或测试语料。
- `CMakePresets.json` 只提供本机预设；CI 显式安装依赖。
- 交叉生成 Linux 对象需要 `clang --target=x86_64-unknown-linux-gnu` 和对应的 `llvm-ar`；在 macOS 上可以构建和结构检查，但不能执行生成的 ELF。
- 正式 Linux 验收必须在 Linux x86-64 上运行 `ctest` 和 `benchmarks/run.py`。

## 6. 工具链选择

CMake 会查找：

| 变量 | 作用 |
|---|---|
| `CMAKE_CXX_COMPILER` | 宿主 C++ 编译器；预设默认 `clang++` |
| `NVLD_LLVM_AR` | `llvm-ar` 路径（测试必需） |
| `NVLD_LLD` | `ld.lld` 路径（测试必需） |
| `NVLD_LLVM_NM` | `llvm-nm` 路径（测试必需） |
| `NVLD_SANITIZE` | 开启 ASan/UBSan |
| `NVLD_BUILD_BENCHMARKS` | 构建 `nvld-n1-bench` |
| `NVLD_VERSION_SUFFIX` | 工具版本后缀；默认 `-dev`，发布构建传空串 |

显式示例：

```sh
cmake --preset clang-release \
  -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
  -DNVLD_LLVM_AR=/usr/lib/llvm-18/bin/llvm-ar \
  -DNVLD_LLD=/usr/lib/llvm-18/bin/ld.lld \
  -DNVLD_LLVM_NM=/usr/lib/llvm-18/bin/llvm-nm
```

## 7. 常见失败

| 现象 | 原因 | 处理 |
|---|---|---|
| `find_program` 找不到 `llvm-ar` / `ld.lld` / `llvm-nm` | LLVM 工具未安装或不在 PATH | 安装 LLVM 18，或用上表变量显式指定 |
| `clang: error: unknown target triple` | Clang 不含 X86 目标 | 使用发行版 Clang/LLVM 18+，确认 `clang --print-targets` 含 x86 |
| 测试生成 ELF 后无法执行 | 宿主不是 Linux x86-64 | 这是预期行为；在 Linux 上重跑，或只做结构检查 |
| `git status` 脏导致发布包失败 | 打包脚本 `--require-clean` | 提交/暂存改动，或在开发包中显式去掉该选项 |
| `project(nvld VERSION ...)` 与 tag 不一致 | 版本未提升 | 先更新 CMake、文档和 changelog，再打 tag |
| `nvld --capabilities` 版本仍是 `-dev` | 发布构建未清空后缀 | 传 `-DNVLD_VERSION_SUFFIX=` |

## 8. QEMU 交叉执行（macOS）

在 macOS 上可以生成 Linux ELF，但不能直接执行。需要验证产物确实能在 Linux 上运行时，可用 QEMU 启动一个最小 initramfs：

```sh
python3 tools/qemu-smoke.py \
  --kernel /path/to/vmlinuz-virt \
  --busybox /path/to/static-busybox \
  --program build/program \
  --expected-exit 42
```

工具会把静态 busybox、目标 ELF 和 `/init` 打包成 initramfs，启动 `qemu-system-x86_64 -nographic`，检查输出中的 `QEMU-LINUX: exit=42`。这只验证跨宿主执行，不是性能测量；性能数据应在真实 Linux x86-64 上采集。内核和 busybox 由调用方提供，工具不联网下载。

## 9. 相关文档

- [发布与版本策略](releasing.md)
- [Benchmark 基础设施](../benchmarks/README.md)
- [Benchmark 汇总](benchmark-report-2026-12-10.md)
- [工程契约](engineering-contract.md)
