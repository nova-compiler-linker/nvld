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
| [协作规则](AGENTS.md) | 后续实现必须遵守的边界和验证要求 |

架构图：[预览](docs/architecture/pipeline.png) · [可编辑 draw.io 文件](docs/architecture/pipeline.drawio)。历史讨论稿保存在 [docs/archive/](docs/archive/)，不作为当前实现依据。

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

当前 NVLD 自有源码共 24,481 行（截至 2026-12-10），其中核心 16,174 行，测试 4,367 行，工具 1,213 行，benchmark 1,657 行，LLD 适配 1,070 行；按含注释／空行的物理源码行统计。NVC 联调在 2026-11-17 记录中另净增 887 行，单独计数。上一轮构建与计数口径见 [检查记录](docs/evidence/implementation-checks-2026-11-17.json)；本轮新增的缓存、布局、发行与 benchmark 基础设施见 [Benchmark 汇总](docs/benchmark-report-2026-12-10.md)。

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


## TODO：发行、体积与 benchmark

以下三项是必须交付的后续工作。首轮 Linux 实机 benchmark 已于 2026-12-10 完成（见 [Benchmark 汇总](docs/benchmark-report-2026-12-10.md)）；勾选项只表示“首轮已覆盖”，未完成的矩阵、真实应用和 CI 门禁仍保留，不能把首轮结果当成最终验收。

### 1. 三平台发行与源码构建

- [x] 建立发行基础设施：`cmake --install` 的 `GNUInstallDirs` 布局、`tools/package-release.py` 确定性 tar.gz/zip、`SOURCE_INFO.json`、`SHA256SUMS`、可选 GPG 签名和源码包；CI/release 工作流已接入。Windows 宿主移植仍未完成，因此当前发行脚本只覆盖 Ubuntu 和 macOS，实际发布包以 release 工作流产出的校验和为准。
- [x] 保持宿主与目标概念独立：发行包和 `--capabilities` 明确写出目标固定为 Linux x86-64 ELF64 静态 ET_EXEC；宿主包不声明 PE／Mach-O 输出。
- [x] 支持从源码构建：`docs/building.md` 记录编译器／CMake 版本、依赖、离线条件、安装布局、工具链选择和失败诊断；`clang-debug`、`clang-release`、`clang-sanitize`、`clang-fuzz` 预设可用。
- [x] 确定版本策略：`project(nvld VERSION ...)` + `NVLD_VERSION_SUFFIX`，tag 为 `v<version>`；协议 schema、对象 ABI、Runtime、N1/N2/N3 扩展和 N2 shape/policy 版本独立记录在 `docs/releasing.md`，缓存按身份失效。
- [x] 建立发版流程：tag 触发、tag 必须在 main、版本与 CMake 一致、构建/测试/打包/校验和/可选签名/Release notes/回滚说明均已写入 `.github/workflows/release.yml` 和 `docs/releasing.md`。
- [x] 建立 CI/CD：Linux 三套预设 + fuzz 构建 + benchmark 冒烟 + 安装/打包冒烟；macOS 由 `NVLD_MACOS_RUNNER` 变量启用（当前私有仓库计划不提供 macOS runner），Windows 探针由 `NVLD_WINDOWS_PROBE` 启用。正式三平台发行验证和 Windows 端口仍待完成。
- [ ] 完成 Windows 宿主适配（文件事务、路径、信号、线程、宽整数）并实际构建、测试、打包；完成后再把 Windows 加入 release 矩阵。

### 2. 体积基线与优化

- [x] 建立体积基线工具 `benchmarks/size.py`：记录六个发行二进制、动态依赖、gzip/strip 字节、生成 ELF 的 `size` 与 LOAD 段、N2 证书/sidecar、N3 map；支持 JSON 和 Markdown 输出。
- [ ] 用固定构建选项和输入实际采集 Release、去调试符号、独立调试文件和可选链接优化的体积数据；当前只有工具，没有对外体积结论。
- [ ] 在同一输入与功能配置下比较 NVLD／LLD 产物，解释对齐空洞、符号表、EH、GOT／IFUNC 和保留节的差异；不能为缩体积偷偷引入范围外的 GC／ICF 或删除语义。
- [ ] 单独统计 N2 证书、缓存增长／清理和 N3 顺序引入的文件增长；体积变化与性能结果一起报告。

### 3. Benchmark 套件与研究验收

- [x] 建立 `benchmarks/` 基础设施：`run.py` 统一入口、`link.py`（N1/N2/N3/LLD/RSS/trace）、`n1_bench.cpp`、`size.py`、JSON/Markdown 输出、CI 冒烟任务；首轮 Linux 全量运行和原始数据见 [Benchmark 汇总](docs/benchmark-report-2026-12-10.md)。
- [x] 首轮已建立固定版本和摘要的 Linux x86-64 合成负载（20k／100k／N3）、真实 NVC e2e 576 例和源码压测 11,299 例；真实应用、编辑轨迹和启动 profile 仍待补。
- [x] 首轮已记录机器、OS、工具链、编译选项、线程数、输入规模、重复次数和原始样本；v2 主机 load average 50–60，最终对外数字仍需空载复测。
- [ ] 比较 NVLD、同提交原版 LLD 和改造版 LLD 的完整阶段时间、CPU、峰值 RSS、I/O 和产物体积；`benchmarks/lld_n1.py` 已覆盖原版/改造版 N1 的计时与字节一致，NVLD/LLD 全阶段和资源指标仍待补，当前不是公平加速比。
- [x] N1：首轮覆盖 off／on／auto、20k／100k、线程数和产物字节一致；不同块长／对齐和回退矩阵仍待补。
- [x] N2：首轮覆盖 20k cold／fast-hit、证书 22.1 MB、sidecar 19 KB、checked-reads 和 100k 失败原因；函数体编辑、候选变化和 COMDAT／归档组轨迹仍待补。
- [x] N3：首轮覆盖 20k／200 members 的 J、pages、order 成本和实际执行；2k 冒烟和历史对比仅作机制证据，缺页／启动时间和 LLD 试链接成本仍待补。
- [ ] 做三项独立及组合消融、重复运行与失败重试检查；`benchmarks/gate.py` 已提供结构/字节一致性和可选基线回退门禁，CI 冒烟已接入；正式阈值、消融矩阵和结果归档仍需数据回填。首轮结果是机制与工程量级证据，不是最终性能验收。
