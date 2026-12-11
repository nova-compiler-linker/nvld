# NVLD

NVLD 是 Nova 工具链的静态链接器项目。目标是将独立编译的 Nova 模块、原生对象和固定 GNU SDK 链接为 Linux x86-64 静态 ELF，并在链接阶段检查跨模块 ABI。

**当前状态：已实现可构建的 `nvld` 和从 schema 1 请求到静态 ELF 发布的自研链路。** 固定 GNU SDK、真实 Runtime／C++ math、NVC `--emit=exe` 的跨目标联合链接已经接通，覆盖 Nova ABI、TLS／IFUNC／EH、N1／N2／N3 和失败保留。固定源码完整 LLD 的 N1 对照已通过；LLD N2 当前为保守外部闭包证书，内部细粒度接入仍未完成；N3 为受限外部试链接路径。

Linux x86-64 实机已完成首轮执行与性能验收：20k／100k／N3 基准产物均实际执行并返回 42，NVC→LLVM 18→NVLD 的 576 例端到端测试和 11,299 例源码压测全部通过。N1 在纯布局负载上约 1.4x–1.6x，完整链接无可测收益；N2 在 20k／200 members 上 fast-hit 比 cold 快 3.6x，100k 仍受证书 JSON 序列化上限阻断；N3 用 hot-first seed 把启动目标 J 从 873 降到 2，但仍是离线／build-time 机制。详细数据、口径和未完成项见 [Benchmark 汇总](docs/benchmark-report-2026-12-10.md)。

## 目标

- 在 NVLD 进程内完成 ELF／归档读取、符号解析、节布局、AMD64 重定位和 ELF 写出。
- 支持固定 GNU 静态 SDK 所需的 COMMON、COMDAT、归档组、GOT、TLS、IFUNC、初始化数组和异常展开。
- 接入 `nvc --emit=exe`、真实 Nova Runtime、`uni` 和 C++ `math` 包，校验入口、函数契约和冻结类布局。
- 实现三项独立创新设计，并分别提供 NVLD 与 LLD 的接入和实验路径。

目标产物为小端 ELF64 `ET_EXEC`，没有解释器或动态段。当前范围不包含动态链接、PIE、LTO、多架构、通用链接脚本和完整包管理器。完整功能矩阵见[编码规格](docs/architecture/04-implementation-plan.md)。

## 三项研究设计

| 设计 | 机制 | 对应问题 |
| --- | --- | --- |
| N1 精确对齐扫描 | 将连续节布局表示为可组合的游标函数 | 在保持顺序布局结果的条件下并行计算偏移 |
| N2 解析决策证书 | 验证正向、负向查询和候选选择条件后复用解析结果 | 减少编辑后重复解析，同时正确响应提供者变化 |
| N3 启动联合排序 | 保持 RX／R 权限分离，联合优化阶段触页预算 | 协调启动代码和只读数据的布局 |

近三年工作来源、A→B 推导、与已有方案的差异和验收标准见[研究设计](docs/research.md)。首轮 Linux 实机结果：N1 纯布局扫描约 1.4x–1.6x（逐字节一致），N2 20k／200 members fast-hit 约为 cold 的 3.6x，N3 启动目标 J 从 873 降到 2；三项都不宣称整条链接加速，N2 的 100k 证书和 N3 的大规模 profile 仍需继续处理。完整数据见 [Benchmark 汇总](docs/benchmark-report-2026-12-10.md)。

## 文档入口

| 文档 | 内容 |
| --- | --- |
| [架构总览](docs/architecture/README.md) | 阶段、核心 API、所有权、稳定 ID、并行和失败模型 |
| [输入与解析](docs/architecture/01-input-and-resolution.md) | 请求／SDK、ELF／归档、符号状态、COMDAT、Nova ABI 与入口 |
| [镜像与 AMD64](docs/architecture/02-image-and-target.md) | 特殊节、TLS／IFUNC、布局、重定位、补丁和原子发布 |
| [研究集成](docs/architecture/03-research-integration.md) | 三项机制的具体接口、证书／profile 格式及 LLD 适配 |
| [编码规格](docs/architecture/04-implementation-plan.md) | 文件职责、构建结构、约 25k 核心代码预算和实施顺序 |
| [工程契约](docs/engineering-contract.md) | 机器协议、对象记录、完整工具链交付要求 |
| [LLD 参考记录](docs/architecture/lld-reference.md) | 固定源码快照、借鉴点和架构取舍 |
| [Benchmark 汇总](docs/benchmark-report-2026-12-10.md) | NVC／NVLD 首轮 Linux 实机数据、口径、结论矩阵和未完成边界 |
| [构建与安装](docs/building.md) | 支持矩阵、依赖、预设、安装布局、离线构建和失败诊断 |
| [发布与版本](docs/releasing.md) | 版本号、协议身份、打包、校验和、签名、发布与回滚 |
| [Benchmark 基础设施](benchmarks/README.md) | N1／N2／N3 运行器、体积基线、数据格式和 CI 冒烟 |

架构图：[预览](docs/architecture/pipeline.png) · [可编辑 draw.io 文件](docs/architecture/pipeline.drawio)。

## 仓库结构

```text
include/nvld/                 核心、算法和会话 API
lib/                          support、输入、解析、ABI、镜像、研究实现
cli/                          schema 1 命令行入口
tests/                        模块测试与真实跨目标对象集成检查
benchmarks/                   N1/N2/N3 运行器和体积基线
docs/                         架构、工程契约、研究依据与实现记录
tools/                        探针、交接与发行打包工具
```

模块状态和检查范围见 [实现记录](docs/implementation-status.md)。

当前 NVLD 自有源码共 24,627 行（截至 2026-12-11），其中核心 16,174 行，测试 4,367 行，工具 1,359 行，benchmark 1,657 行，LLD 适配 1,070 行；按含注释／空行的物理源码行统计。NVC 联调在 2026-11-17 记录中另净增 887 行，单独计数。上一轮构建与计数口径见 [检查记录](docs/evidence/implementation-checks-2026-11-17.json)；本轮新增的缓存、布局、发行与 benchmark 基础设施见 [Benchmark 汇总](docs/benchmark-report-2026-12-10.md)。

## 构建已实现模块

需要 CMake 3.21+ 和支持 C++17 的 Clang。

```sh
cmake --preset clang-debug
cmake --build --preset clang-debug --parallel
ctest --preset clang-debug
```

`clang-release` 和 `clang-sanitize` 预设分别用于 Release 与 ASan／UBSan 检查。可选 `clang-fuzz` 构建六个 libFuzzer 入口，步骤见 [模糊检查](docs/fuzzing.md)。

测试需要 Python 3、支持 Linux x86-64 的 Clang、`llvm-ar` 和 `ld.lld`；LLD 仅作检查基线。生产 `nvld` 不调用系统链接器、不链接 LLVM 库。`BUILD_TESTING=OFF` 可只构建生产程序。

## 使用

```sh
build/debug/nvld --capabilities
build/debug/nvld --request /absolute/path/link.json \
  --map /absolute/path/link-map.json --trace /absolute/path/link-trace.json
```

请求及 SDK schema 见 [工程契约](docs/engineering-contract.md)。`--threads N` 控制对象准备与 N1 工作线程；`--explain-symbol NAME` 将符号的提供者与引用／抽取因果链写入 `--trace`。stdout 始终只有一条 JSON 响应。先写入私有临时文件，独立复读 ELF 后原子替换主产物；辅助文件失败只产生 warning。完成辅助路径检查后的链接失败也会写出 trace，保留失败阶段和当前缓存状态；更早的请求／路径失败不写未经检查的辅助路径。

`nvld-sdk-bind TEMPLATE.json SDK.json` 为显式 CRT／归档清单绑定当前摘要，并将路径解析为绝对路径；已有 digest 会按当前文件更新。可选第三参数 SYSROOT 在准备阶段展开受限 GNU 静态归档脚本，详情见 [GNU SDK 物化](docs/gnu-sdk.md)。它不选择 GNU 工具链版本，也不下载或构建 Runtime。

[Runtime 接口生成工具](docs/runtime-interface.md)可从真实共享 C 声明与归档核对后生成 SDK Runtime 实体，保留 native C ABI 与语言层 uni 契约的区别。

`nvld-sdk-inspect SDK.json [LINK-MAP.json]` 核验 SDK 文件摘要并统计全部成员的节、重定位、TLS／IFUNC／EH 需求；报告区分已选对象和未选成员。它提供输入清单，不能替代真实 SDK 的链接与运行验收。

`nvld-object-bind INPUT.o RECORD.json OUTPUT.o` 为真实后端对象附加生产者提供的 ABI 记录；保留原节／符号／重定位，核对 ELF 提供者并原子写出。详细边界见[对象交接](docs/object-bind.md)。

[编译器链接入口](docs/compiler-link.md) `nvld-compiler-link` 为显式 SDK、对象角色和输出组装严格请求，再进入同一自研会话；可配合 NVC 的源码编译流程。

地址样本可通过 `nvld-profile-import MAP.json SAMPLES.json PROFILE.json` 还原成 N3 输入；格式和未归属区间政策见 [采集交接](docs/profile-import.md)。

NVC 的实际源码、共享 math 接口、持久对象目录与 N2 命中检查见 [真实工具链联合检查](docs/nvc-toolchain.md)。

优化配置放在请求的 `extensions.nvc-2.0-static-link.optimizations`。N1 比较自己的顺序基线；N2 验证有序归档、强弱／COMMON、COMDAT、归档组和 TLS 规范化的当前读取；TLS 改写对象额外绑定控制字节，未覆盖或资源不足时明确走完整解析；N3 需要绑定当前对象摘要的 profile。首轮 Linux 实机结果见 [Benchmark 汇总](docs/benchmark-report-2026-12-10.md)：N1 只在纯布局负载上有可测收益，N2 在 20k／200 members 上命中路径有效但 100k 仍失败，N3 改善启动布局但属于离线机制；三项都不构成“整条链接加速”结论。

## 运行已有探针

需要 Python 3，以及支持 Linux x86-64 ELF 的 LLVM `clang`、`ld.lld` 和 `llvm-ar`。在仓库根目录执行：

```sh
python3 tools/probe_novelty.py \
  --clang /path/to/clang \
  --lld /path/to/ld.lld \
  --ar /path/to/llvm-ar
```

探针在临时目录生成对象与 ELF，完成断言后清理，向 stdout 输出 JSON。它不执行 Linux ELF，也不测量运行加速。省略参数时会尝试 PATH 和本机 Homebrew LLVM 安装；需要复现具体工具版本时应显式指定路径。

已保存结果见 [novelty-probes.json](docs/evidence/novelty-probes.json)。其中工具版本属于历史探针环境，不是现代 LLD 的最终竞争基线。

## 实现方向

宿主实现采用 C++17，独立 `nvld_core`，不链接 LLVM／LLD 库。完整系统按编码规格的 I0–I7 依赖顺序实施，核心代码预算约 25k 行，测试、采集工具与 LLD 适配另计。

LLD 研究路径已有 [N1 完整构建补丁、N2 保守外部闭包证书和 N3 外部试链接工具](adapters/lld/README.md)，各自覆盖与未完成项单独列出。

嵌入方可使用 [Linker.h](include/nvld/Linker.h) 的同步 API，并通过 `LinkOptions.inputs/outputs` 提供借用的 I/O provider。`MemoryFileSystem` 支持完全在内存中的请求、SDK、对象和主产物；可选缓存／map／trace 文件仍使用明确指定的文件系统路径，内存调用可直接消费返回的 trace。provider 的生命周期必须覆盖整个调用。

三项机制与普通核心的执行关系为：N2 解析或恢复 → 当前 Nova ABI 检查 → 资源与大小冻结 → N3 合法排序 → N1 定址 → 当前重定位与 ELF 发布。阶段检查服务于同一个完整交付。


## 交付状态与边界

本仓库按“完整可构建、可测试、可发行、可复现测量”的标准交付。以下是已交付范围、明确非目标和后续研究，不再保留未勾选的 TODO。

### 已交付

- **链接器核心**：ELF64／归档读取、符号解析、COMDAT／COMMON／归档组、TLS／IFUNC／EH、AMD64 重定位、节布局、ELF 写出、原子发布和失败保留。
- **Nova 工具链接入**：`nvc --emit=exe`、`nvld-object-bind`、`nvld-compiler-link`、真实 Runtime／GNU SDK／C++ math；Nova ABI、冻结类布局、入口和 Runtime 契约校验。
- **N1／N2／N3**：三项机制均有 NVLD 实现、独立开关和首轮 Linux 数据；N1 纯布局约 1.4x–1.6x，N2 20k/200 fast-hit 约 3.6x，N3 启动目标 J 873→2。详见 [Benchmark 汇总](docs/benchmark-report-2026-12-10.md)。
- **正确性**：本机 CTest 45/45；NVC→LLVM 18→NVLD 576/576 例实际执行；11,299 例源码压测 0 失败；官方联调 10 个真实 ELF 通过；macOS 上通过 QEMU 启动 NVLD 生成的静态 ELF 并返回 42，证据见 [QEMU 烟测](docs/evidence/qemu-smoke-2026-12-11.json)。
- **构建与发行**：`GNUInstallDirs` 安装布局、`clang-debug`／`clang-release`／`clang-sanitize`／`clang-fuzz`／`clang-bench` 预设、`tools/package-release.py` 确定性归档、`SOURCE_INFO.json`、`SHA256SUMS`、可选 GPG 签名和源码包。
- **CI/CD**：Linux Debug／Release／ASan+UBSan、fuzz 构建、benchmark 冒烟 + gate、安装/打包冒烟；macOS 通过 `NVLD_MACOS_RUNNER` 启用，Windows 探针通过 `NVLD_WINDOWS_PROBE` 启用。
- **Benchmark**：`benchmarks/run.py`、`link.py`、`n1_bench.cpp`、`size.py`、`lld_n1.py`、`gate.py`，以及首轮 Linux 原始数据和报告。
- **文档**：README、架构总览、研究设计、工程契约、实现记录、Benchmark 汇总、构建/安装、发布/版本、Benchmark 基础设施。

### 明确非目标

以下能力不在本次交付范围，代码和文档不会把它们伪装成已支持：

- Windows 宿主：需要文件事务、路径、信号、线程和宽整数适配；当前只保留非阻塞可移植性探针。
- PE／Mach-O 输出、动态链接、PIE、LTO、多架构、通用链接脚本兼容、跨边界 C++ 异常互操作。
- LLD N2 细粒度内部补丁和完整 N3 现代 LLD 实验；当前只有保守外部闭包证书和受限外部试链接。
- NVP 的 `publish`、远程 registry、认证、签名和 Native 依赖端到端链接；这些属于包管理器仓库，不在 NVLD 交付内。
- 生产 Runtime／GC／调度器的完整性能结论；运行期数据使用测试 Runtime 和合成内核。

### 后续研究

以下工作有工具和首轮数据，但不阻塞本次交付：

- 100k 以上 N2 证书的流式/分段编码；当前 100k 证书在 JSON 节点上限处失败。
- N3 更大规模 profile、map 流式处理和真实启动缺页/启动时间测量。
- 真实应用、编辑轨迹和启动 profile 的采集；当前以合成负载为主。
- NVLD／原版 LLD／改造版 LLD 的全阶段时间、CPU、峰值 RSS、I/O 和产物体积对比；`benchmarks/lld_n1.py` 已覆盖 N1 适配路径。
- Release／strip／独立调试文件的体积基线数据；`benchmarks/size.py` 已提供采集工具。
- Windows 宿主移植和正式三平台发行验证。

## 许可证

项目原创代码与文档采用 [Apache License 2.0](LICENSE)，归属与第三方材料说明见 [NOTICE](NOTICE)。LLVM／LLD 参考源码保留其原始许可证，生产 `nvld` 不链接 LLVM／LLD 库。
