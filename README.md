# NVLD

NVLD 是 Nova 工具链的静态链接器项目。目标是将独立编译的 Nova 模块、原生对象和固定 GNU SDK 链接为 Linux x86-64 静态 ELF，并在链接阶段检查跨模块 ABI。

**当前状态：已实现可构建的 `nvld` 和从 schema 1 请求到静态 ELF 发布的自研链路。** 当前检查覆盖 Nova ABI、真实 ELF／归档、TLS／IFUNC／EH、N1、N2 证书回放及 N3 联合排序。固定 GNU SDK、真实 Runtime／`uni`／C++ `math`、LLD N2、完整 LLD 集成及 Linux 执行／性能验收仍在推进；合成 SDK 测试不能替代这些验收。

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

近三年工作来源、A→B 推导、与已有方案的差异和验收标准见[研究设计](docs/research.md)。算法收益留待完整实现后的双系统实验确认。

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
| [协作规则](AGENTS.md) | 后续实现必须遵守的边界和验证要求 |

架构图：[预览](docs/architecture/pipeline.png) · [可编辑 draw.io 文件](docs/architecture/pipeline.drawio)。历史讨论稿保存在 [docs/archive/](docs/archive/)，不作为当前实现依据。

## 仓库结构

```text
include/nvld/                 核心、算法和会话 API
lib/                          support、输入、解析、ABI、镜像、研究实现
cli/                          schema 1 命令行入口
tests/                        模块测试与真实跨目标对象集成检查
docs/                         架构、工程契约、研究依据与实现记录
tools/                        探针与交接工具
```

模块状态和检查范围见 [实现记录](docs/implementation-status.md)。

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

请求及 SDK schema 见 [工程契约](docs/engineering-contract.md)。`--threads N` 控制对象准备与 N1 工作线程；`--explain-symbol NAME` 将符号的提供者与引用／抽取因果链写入 `--trace`。stdout 始终只有一条 JSON 响应。先写入私有临时文件，独立复读 ELF 后原子替换主产物；辅助文件失败只产生 warning。

`nvld-sdk-bind TEMPLATE.json SDK.json` 为显式 CRT／归档清单绑定当前摘要，并将路径解析为绝对路径；已有 digest 会按当前文件更新。它不选择 GNU 工具链版本，也不下载或构建 Runtime。

`nvld-sdk-inspect SDK.json [LINK-MAP.json]` 核验 SDK 文件摘要并统计全部成员的节、重定位、TLS／IFUNC／EH 需求；报告区分已选对象和未选成员。它提供输入清单，不能替代真实 SDK 的链接与运行验收。

地址样本可通过 `nvld-profile-import MAP.json SAMPLES.json PROFILE.json` 还原成 N3 输入；格式和未归属区间政策见 [采集交接](docs/profile-import.md)。

优化配置放在请求的 `extensions.nvc-2.0-static-link.optimizations`。N1 比较自己的顺序基线；N2 验证有序归档、强弱／COMMON、COMDAT、归档组和 TLS 规范化的当前读取；TLS 改写对象额外绑定控制字节，未覆盖或资源不足时明确走完整解析；N3 需要绑定当前对象摘要的 profile。当前没有真实性能收益结论。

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

LLD 研究路径已有 [N1 桥接补丁和 N3 外部试链接工具](adapters/lld/README.md)，各自覆盖与未完成项单独列出。

嵌入方可使用 [Linker.h](include/nvld/Linker.h) 的同步 API，并通过 `LinkOptions.inputs/outputs` 提供借用的 I/O provider。`MemoryFileSystem` 支持完全在内存中的请求、SDK、对象和主产物；可选缓存／map／trace 文件仍使用明确指定的文件系统路径，内存调用可直接消费返回的 trace。provider 的生命周期必须覆盖整个调用。

三项机制与普通核心的执行关系为：N2 解析或恢复 → 当前 Nova ABI 检查 → 资源与大小冻结 → N3 合法排序 → N1 定址 → 当前重定位与 ELF 发布。阶段检查服务于同一个完整交付。
