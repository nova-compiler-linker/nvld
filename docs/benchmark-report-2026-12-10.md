# Nova 编译器与链接器 Benchmark 汇总（2026-12-10）

本文汇总两条独立测量线，并给出可公开引用的口径、原始数据位置和未完成边界：

1. **编译器侧（NVC 前端／中端／LLVM 18 后端）**：源码到 IR、源码到目标文件、最终可执行文件运行期、八类语言特性扩展。数据来自 `nvc/docs/benchmarks/performance.md`（2026-12-09）及 `nvc/benchmarks/results/`，由编译器组测量。
2. **链接器侧（NVLD N1／N2／N3）**：Linux x86-64 实机上的端到端链接、布局扫描、解析缓存、启动布局，以及 `ld.lld` 参考。数据来自 2026-12-10 的 v2 实机结果包，由链接器组测量。

两条测量线使用不同机器、不同负载和不同对照组，**绝对毫秒数不能跨线比较**。本文只在一节内部做同轮对比，所有结论都带适用边界。

---

## 0. 一页结论

| 维度 | 结果 | 可以怎么说 | 不能怎么说 |
|---|---|---|---|
| 编译器源码→IR | 三个标量内核全部快于 Clang -O2，比值 0.17x–0.83x | NVC 的源码到 IR 编译吞吐有优势 | 不能推出生成代码质量或完整程序性能更好 |
| 编译器源码→对象 | `--opt 0` 三个用例快于 Clang；`--opt 2` 三个都慢 | 快速编译端点有优势，高质量端点仍有差距 | 不能宣称源码到目标文件全面胜出 |
| 生成代码运行期 | `call_chain` 约 1.02x；`branch_chain` 2.07x；`range_sum` 16.6x | 普通调用路径与 Clang/GCC 基本持平 | `range_sum` 的倍数含 Nova trap 语义，不是纯机器码差距 |
| 特性运行期 | `--opaque` 公平边界下 classes 0.97x、references 1.07x | 逐次构造／引用调用已接近 Clang | 原始 90x/44x 主要是 C++ 常量折叠，不能直接引用 |
| N1 布局扫描 | 10M items 并行 1.38x–1.61x，逐字节一致 | 纯布局阶段有可复现加速 | 20k/100k 完整链接没有可测收益 |
| N2 解析缓存 | 20k/200 上 fast-hit 比 cold 快 3.6x；证书 22.1MB，sidecar 19KB | 缓存命中路径有效，checked-reads 从 82,517 降到 0 | 100k 仍因 JSON 节点上限不可用；不能宣称所有规模可用 |
| N3 启动布局 | J 从 873 降到 2，代码页 14→1、只读页 18→1，order 约 418ms | 启动布局目标显著改善，机制成立 | 不是在线链接加速；N3 端到端仍慢于 baseline，应离线使用 |
| 端到端正确性 | NVC→LLVM 18→NVLD 576/576 例实际执行通过；压测 11,299/11,299 | 统一 pipeline 的正确性已覆盖 | 不代表所有语言特性、生产 Runtime 或性能已验收 |
| `ld.lld` 参考 | 20k 176.9ms、100k 401.5ms | 只作为工程量级参照 | LLD 不做 Nova ABI/SDK 校验，不能当公平加速比 |

**一句话版本：** 编译器的源码→IR 与缓存命中路径有真实收益；N1/N3 是机制级收益，不是整条链接加速；N2 在 20k 可用、100k 仍被序列化上限卡住。所有对外表述都应带上负载、规模和对照组。

---

## 1. 口径与不可比边界

### 1.1 两条测量线不是同一台机器

| 项目 | 编译器侧（NVC） | 链接器侧（NVLD v2） |
|---|---|---|
| 主机 | WSL2，Linux 6.18.58.1，x86-64 | Ubuntu 24.04.4，Linux 5.15.0-119-generic，x86-64 |
| CPU | AMD Ryzen 7 8845H，16 逻辑核，`taskset -c 2` | Intel Xeon Gold 6530，128 线程 |
| 内存／负载 | 单核绑定，未记录系统负载 | 测试期间有无关 `rg` 持续占用约 10 核，load average 50–60 |
| 编译器 | NVC Release + LLVM 18.1.8；对照 Clang 21.1.8、GCC 15.2.0 | clang/clang++ 18.1.3、LLVM 18.1.3、LLD 18.1.3 |
| 采样 | 编译 2 预热 + 7 次中位数；特性 1 预热 + 3 次；运行期 100k 调用 | 链接 5 次（100k 为 3 次）中位数；运行期按用例 |

因此：

- 不能把“编译器 79.2ms”与“链接器 499.6ms”放进同一张速度表。
- v2 的绝对毫秒数受 50–60 的 load average 影响，**同轮内相对值可用，跨轮／跨机绝对值不可用**。
- v1 与 v2 之间也不要直接比较绝对值；v2 换了主机负载、证书格式和代码。

### 1.2 对照组不是等价物

- `ld.lld` 只做 ELF 链接，不执行 Nova ABI、Runtime、SDK 快照和对象绑定校验；NVLD 的 2.8x/6.8x 差距包含这些额外工作，不能写成“NVLD 比 LLD 慢几倍”。
- Clang/GCC 的 `-O2` 与 NVC 的 Pass 管线、后端 `--opt 2` 不是同一套优化等级；只做端到端时间对比，不做逐 Pass 等价推断。
- 运行期数据使用**测试 Runtime**（GC、格式化 I/O、调度器的首版实现），不是生产 Runtime；不能外推为完整应用性能。
- 编译器侧的对照是三个等价标量内核；特性扩展是 NVC-only，没有 Clang/GCC 对照行，不能把两者混成一张总表。

### 1.3 版本与数据包

| 项目 | 版本／摘要 |
|---|---|
| NVLD 测量基线 | `ddc24263e2b179a8f9e1385fd312a8e770bb2943`（dirty） |
| NVLD 优化提交 | `3a6cba2081cff5574900797d0d85422d9a1381d6`（本报告附带，功能等价于测量时的本地改动） |
| NVC 测量版本 | 报告记录为 `9cefdbd` + 优化改动；最新合并提交 `b6cedfdf3c7424317916352d89df974f24804715` |
| v2 结果包 | `nova-bench-v2-results-20261210.zip`，SHA-256 `0c04c80213126d6d4b7f384cc81b7a0fa56fbfcc095e67762b1e72e717eb3f10` |
| v2 一键包 | `nova-bench-linux-x86_64-v2-20261210.zip`，SHA-256 `c77d8763068f2d79a2aca8dd50ea6e2b3cc0f5ef6ca9e14cad607abf088f4eda` |
| 统一 pipeline 包 | `nova-e2e-gcc-lld-linux-x86_64-20261210.zip`，SHA-256 `0ffe1611b3ffe6cb01b2456e9491d89bf7b894a7abd54ed66f46c4108c5eecf4` |

---

## 2. 编译器侧：NVC

> 数据来源：`nvc/docs/benchmarks/performance.md`（2026-12-09）与 `nvc/benchmarks/results/`。本节引用该报告的数字，不重新解释为最新提交之后的独立测量。报告记录 NVC 源码版本为 `9cefdbd` 加优化改动；最新提交 `b6cedfd` 合并了报告、图表和定长数组边界检查优化。

### 2.1 源码→IR：三个标量内核全部快于 Clang -O2

测量对象是真实 `.nova` 源码，经前端、lowering、固定 Pass 管线，输出交付 IR 与配对 manifest。时间是完整 CLI 链路，包含进程启动、文件读写和清单生成。

| 工作负载 | 规模 | 优化前 NVC | 最终 NVC | Clang -O2 | 最终 NVC / Clang |
|---|---:|---:|---:|---:|---:|
| branch_chain | 8 | 7.3 ms | 3.7 ms | 19.6 ms | 0.19x |
| branch_chain | 32 | 20.9 ms | 4.1 ms | 21.1 ms | 0.20x |
| branch_chain | 128 | 123.6 ms | 10.3 ms | 26.1 ms | 0.40x |
| branch_chain | 512 | 2,554.1 ms | 33.9 ms | 54.5 ms | 0.62x |
| branch_chain | 1024 | 13,725.1 ms | 79.2 ms | 116.7 ms | **0.68x** |
| many_functions | 32 | 31.0 ms | 5.4 ms | 22.7 ms | 0.24x |
| many_functions | 128 | 151.9 ms | 13.8 ms | 36.9 ms | 0.38x |
| many_functions | 512 | 1,293.5 ms | 54.7 ms | 83.3 ms | 0.66x |
| many_functions | 1024 | 4,708.7 ms | 124.9 ms | 150.5 ms | **0.83x** |
| loops | 8 | 12.4 ms | 3.5 ms | 22.7 ms | 0.15x |
| loops | 16 | 34.9 ms | 4.4 ms | 25.7 ms | 0.17x |
| loops | 32 | 225.0 ms | 7.6 ms | 32.4 ms | 0.23x |
| loops | 64 | 2,645.5 ms | 11.3 ms | 48.4 ms | 0.23x |
| loops | 128 | 38,068.1 ms | 18.3 ms | 110.2 ms | **0.17x** |

解读：

- 三个内核在全部测试规模上都低于 1.0，即 NVC 的源码→IR 时间低于 Clang -O2。
- 规模越大，优势越小：`branch_chain` 从 0.19x 收敛到 0.68x，`many_functions` 从 0.24x 收敛到 0.83x。说明固定开销已经不是主要瓶颈，随函数／指令增长的中端处理和 IR 输出才是。
- `many_functions` 1024 已有 1,026 个参数、约 3.58 MB IR，是最接近 Clang 的用例。
- 这是**编译期吞吐**结论，不是生成代码质量结论；不能用它反推运行期性能。

### 2.2 源码→目标文件：快速端点胜出，高质量端点仍有差距

对象端点通过 `nvc --emit=obj --backend ...` 直接调用 LLVM 18 后端，不含最终链接；清单桥一列保留 Python 桥作为对照。Clang/GCC 是单进程 `-c`。

| 用例 | NVC 原生 `--opt 2` | NVC 原生 `--opt 0` | NVC 清单桥 `--opt 2` | Clang -O2 | GCC -O2 |
|---|---:|---:|---:|---:|---:|
| branch_chain 1024 | 298.1 ms | 173.6 ms | 348.4 ms | 193.1 ms | 743.9 ms |
| many_functions 1024 | 844.1 ms | 377.4 ms | 876.9 ms | 408.0 ms | 230.8 ms |
| loops 128 | 162.9 ms | 56.8 ms | 195.6 ms | 119.2 ms | 197.5 ms |

解读：

- 原生 `--emit=obj` 去掉了清单桥，`--opt 2` 从 348.4/876.9/195.6 ms 降到 298.1/844.1/162.9 ms。
- `--opt 0` 下三个用例都快于 Clang（173.6 < 193.1、377.4 < 408.0、56.8 < 119.2），但 `--opt 0` 与 Clang `-O2` 不是同一代码质量档位，不能直接写成“全面胜出”。
- `--opt 2` 下三个用例仍慢于 Clang：branch 约 1.54x、many 约 2.07x、loops 约 1.37x；要追平还需分别减少约 35%、52%、27% 的时间。
- GCC 在 `branch_chain`/`loops` 上明显慢于 NVC；但在 `many_functions` 上 GCC 230.8 ms 快于 NVC 844.1 ms，这是当前真实差距，不应隐藏。

### 2.3 生成代码运行期：标量内核

每个样本 100,000 次调用，2 次预热、7 次采样取中位数；NVC 后端 `--opt 2`，C++ 对照 Clang/GCC `-O2`；三个内核的 checksum 必须一致。

| 内核 | NVC（ns/次） | Clang -O2（ns/次） | GCC -O2（ns/次） | NVC/Clang |
|---|---:|---:|---:|---:|
| range_sum | 25.49 | 1.53 | 7.01 | 16.6x |
| branch_chain | 7.42 | 3.59 | 4.40 | 2.07x |
| call_chain | 28.50 | 27.83 | 28.39 | 1.02x |

checksum：`range_sum` 151,980,680、`branch_chain` 2,655,632、`call_chain` 7,999,685。

解读：

- `call_chain` 与 Clang/GCC 基本持平（1.02x），说明标量函数调用、参数传递和普通控制流没有系统性退化。
- `branch_chain` 约 2.1x，主要来自分支和检查路径。
- `range_sum` 约 16.6x，**不能直接解释为机器码质量差**：Nova 每次整数加法都必须检查溢出并 trap；Clang 可以利用 C++ 有符号溢出未定义行为，把固定范围求和识别成闭式表达式。两者的语义前提不同。
- 这组数据使用测试 Runtime；生产 Runtime、GC、调度器需要单独验收。

### 2.4 特性内核：原始倍数与公平边界

五个同步特性内核的最终可执行文件时间，20,000 次调用／样本，单位 ns/次，NVC 使用测试 Runtime，C++ 为 Clang/GCC `-O2`。

| 内核 | NVC | Clang -O2 | GCC -O2 | NVC/Clang |
|---|---:|---:|---:|---:|
| arrays | 72.5 | 38.9 | 23.5 | 1.86x |
| strings | 120.9 | 67.4 | 65.4 | 1.79x |
| classes | 137.7 | 1.53 | 1.55 | 90.2x |
| references | 67.7 | 1.54 | 1.60 | 44.0x |
| match | 76.7 | 42.6 | 101.7 | 1.80x |

`classes`/`references` 的原始 C++ 对照把固定 64 次循环、对象构造和引用递增整段折叠成闭式表达式，不能代表逐次调用成本。用 `--opaque` 给构造器、方法和引用函数加 `noinline`、保留调用边界后：

| 内核 | NVC | Clang -O2 opaque | NVC/Clang |
|---|---:|---:|---:|
| classes | 136.3 | 141.1 | **0.97x** |
| references | 70.5 | 66.0 | **1.07x** |

解读：

- 在公平边界下，classes/references 已经接近 Clang（0.97x/1.07x）；原始 90x/44x 主要反映 C++ 整段折叠，不是 NVC 每条指令慢几十倍。
- arrays/strings 仍慢于 C++ 对照：arrays 约 72 ns/次，剩余主要是边界检查和循环本身；strings 约 121 ns/次，剩余主要是借用／长度路径和测试 Runtime。
- `match` 已接近 Clang（1.80x），且快于 GCC（101.7 ns/次）；简单控制流和标量运算的代码生成是健康的。
- async/生成器目前只有正确性 e2e，没有最终可执行文件计时，不能宣称运行期性能。

### 2.5 八类语言特性扩展（NVC-only）

这组数据用于评估 NVC 自身的扩展性和回归，**没有 Clang/GCC 对照行**。数组/字符串/类等合成源容易被 Clang 常量折叠，async/生成器没有单一等价 C++ 源，因此不做跨编译器结论。

| 特性 | 规模 | 源码→IR | 交付 IR | IR 指令数 | 对象桥端点 |
|---|---:|---:|---:|---:|---:|
| arrays | 256 | 4.5 ms | 48.6 KB | 610 | 54.7 ms |
| strings | 128 | 34.9 ms | 964.2 KB | 11,538 | 139.4 ms |
| classes | 64 | 15.1 ms | 457.6 KB | 4,935 | 86.5 ms |
| references | 256 | 15.3 ms | 549.3 KB | 3,844 | 106.6 ms |
| match | 256 | 5.4 ms | 64.6 KB | 769 | 51.6 ms |
| async | 128 | 46.3 ms | 1.33 MB | 19,929 | 121.1 ms |
| generators | 128 | 156.2 ms | 3.04 MB | 48,089 | 207.7 ms |
| multi_module | 64 | 10.7 ms | 200.8 KB | 1,619 | 65.5 ms |

- `generators` 是最重的特性路径：128 个生成器产生约 3.04 MB IR，优化 Pass 和打印器都随 IR 体积线性增长。
- async 128 为 46.3 ms，生成器 128 为 156.2 ms；两者都包含状态机、帧布局和 suspend/resume 展开，不能只按函数个数估算。
- 对象桥端点的小程序约 50–60 ms，主要是桥接和后端进程固定成本，不是前端或 lowering 的耗时。
- 多模块 64 个模块的源码→IR 只有 10.7 ms，说明模块合并/前端分析不是当前主要瓶颈；更大规模应用仍需单独测量。

### 2.6 本轮优化增量

针对特性路径的五项普适改动（不是样例特判）：

1. 标量引用参数和只读标量引用不再被当作 GC 管理对象；`&int` 的纯标量调用不再生成 `roots_enter`/`region_enter`。
2. 类方法不再因为存在 `self` 参数就强制建立 roots/region；只读标量字段方法可以直接使用 SSA，构造函数和含管理表达式的调用仍保留。
3. 字符串字面量和源文件路径共享内部全局；字符串/数组字段提取复用每个 SSA 值的一个临时聚合槽，避免重复的 alloca/store/load。
4. async/生成器的帧溢出只强制溢出跨基本块使用的标量；指针/聚合和取消/作用域句柄仍保留帧槽与 GC 指针映射。
5. IR 打印器缓存类型文本和全局引用文本；不改变交付文本。

特性路径优化前后（进程内阶段剖析，单位 ms）：

| 用例 | 优化前阶段合计 | 优化后阶段合计 | 优化前 IR | 优化后 IR | 优化前指令 | 优化后指令 |
|---|---:|---:|---:|---:|---:|---:|
| references 256 | 24.7 | 9.6 | 1.18 MB | 549 KB | 11,019 | 3,844 |
| classes 64 | 13.9 | 9.2 | 582 KB | 458 KB | 6,343 | 4,935 |
| strings 128 | 33.4 | 25.5 | 1.09 MB | 964 KB | 12,946 | 11,538 |
| generators 128 | 165.8 | 145.4 | 3.65 MB | 3.04 MB | 62,437 | 48,089 |

最终可执行文件侧的本轮优化还把特性运行期从 arrays 2,798 ns、classes 43,459 ns、references 3,774 ns 降到 72 ns、138 ns、68 ns；`range_sum` 从 31.05 ns 降到 25.49 ns。这些变换按 IR/AST 结构判定，含 managed 字段或逃逸的对象继续走保守路径。

### 2.7 编译器侧验证

| 检查 | 结果 |
|---|---|
| IR / Pass / 优化 / lowering 单测 | `nvc-ir-tests` 21、`nvc-pass-tests` 15、`nvc-optimization-tests` 46、`nvc-lowering-tests` 22 groups 全部通过 |
| 相关 CTest | parser、middle contract/ir/passes/optimizations/lowering/lower-demo/pipeline-demo、compiler interface，共 9/9 |
| 大规模源码压测 | 11,299 例，0 失败，8 并发 14.3 s |
| 端到端 NVLD | 默认 192 例、扩展 576 例，均 0 失败 |
| 官方 NVLD 联调 | modules/math/async/input/trap × plain/optimized 共 10 个 ELF 实际执行通过 |

压测发现并修复了一个真实问题：畸形类成员会让 Parser 的错误恢复在 `;` 上反复调用而不消费 token，导致 `nvc` 挂起；修复位于 `src/Parse/Parser.cpp`，回归在 `tests/test_parser.cpp`。

---

## 3. 链接器侧：NVLD v2 Linux 实机

> 数据来源：`nova-bench-v2-results-20261210.zip`。测量时 NVLD 为 `ddc2426` + 本地优化改动；这些改动已整理为提交 `3a6cba2`，功能等价。主机负载约 50–60（128 核），绝对毫秒数偏高，同轮相对值可用。

### 3.1 负载与方法

| 目录 | 规模 | ITER | 说明 |
|---|---|---:|---|
| `20k/` | 20,000 sections / 200 archive members / 4 threads | 5 | `./run.sh all`，含 N1、N2、N1 microbench、NVC 中端 |
| `100k/` | 100,000 sections / 1,000 members / 4 threads | 3 | `SECTIONS=100000 MEMBERS=1000 ./run.sh link` |
| `n3/` | 主 link 2k；N3 20k / 200 members | 3 | `N3=1 N3_SECTIONS=20000 N3_MEMBERS=200 ./run.sh link` |

每个模式都检查：

- 产物是否与关闭优化时的基线逐字节一致（N3 例外，N3 改变布局，检查行为、权限与合法性）；
- 产物是否能在本机 Linux x86-64 实际执行，退出码是否为 42；
- N2 是否命中，证书大小、checked-reads、resolve 时间是否记录；
- N1 是否扫描了预期数量的 section，是否与顺序扫描逐字节一致。

### 3.2 20k / 200 members

| run | median ms | resolve ms | layout ms | N1 scanned | N2 status | byte-equal |
|---|---:|---:|---:|---:|---|---|
| `nvld_n1_off_t1` | 499.598 | 10.674 | 9.483 | 0 | off | yes |
| `nvld_n1_on_t1` | 582.188 | 11.117 | 83.802 | 20,208 | off | yes |
| `nvld_n1_on_t4` | 597.995 | 82.299 | 11.533 | 20,208 | off | yes |
| `nvld_n1_auto_t4` | 594.092 | 85.604 | 12.910 | 0 | off | yes |
| `nvld_n2_cold_lean` | 5,092.729 | 1,891.176 | 74.189 | 0 | miss（证书 22.1 MB） | yes |
| `nvld_n2_hit_lean` | 1,403.166 | 901.585 | 81.391 | 0 | hit（fast-hit） | yes |
| `lld_reference` | 176.941 | — | — | — | — | no |

- 基线产物 1,213,536 bytes，SHA-256 `a9ba93e684671e8a…`；所有 NVLD 产物实际执行退出码 42。
- N2 命中路径比 cold 快 **3.6x**（5,092.7 → 1,403.2 ms），resolve 从 1,891.2 ms 降到 901.6 ms。
- N1 的 layout 列在 on_t1 下为 83.8 ms，明显高于 off 的 9.5 ms；这是当前高负载下的调度噪声，结合 100k 和 microbench 一起看，不能据此说 N1 有端到端收益。
- `lld_reference` 只做 ELF 链接，不做 Nova ABI/SDK 校验，不是公平加速比。

### 3.3 100k / 1,000 members

| run | median ms | resolve ms | layout ms | N1 scanned | N2 status | byte-equal |
|---|---:|---:|---:|---:|---|---|
| `nvld_n1_off_t1` | 2,712.140 | 204.075 | 208.794 | 0 | off | yes |
| `nvld_n1_on_t1` | 3,202.515 | 195.681 | 285.401 | 101,008 | off | yes |
| `nvld_n1_on_t4` | 3,091.259 | 202.345 | 284.883 | 101,008 | off | yes |
| `nvld_n1_auto_t4` | 2,721.562 | 127.989 | 202.850 | 101,008 | off | yes |
| `nvld_n2_cold_lean` | 8,804.687 | 5,090.006 | 196.520 | 0 | miss（absent） | yes |
| `nvld_n2_hit_lean` | 9,793.057 | 4,819.726 | 281.951 | 0 | miss（absent） | yes |
| `lld_reference` | 401.513 | — | — | — | — | no |

- 基线产物 6,051,728 bytes，SHA-256 `ddae94762aa3a0de…`；所有 NVLD 产物实际执行退出码 42。
- N1 on 没有收益，100k 下 on 比 off 慢约 0.5–0.7 s；auto 与 off 基本持平。
- N2 的 cold/hit 都是 `miss (absent)`：完整证书在编码阶段就失败，缓存目录没有可用证书，所以 hit 并不存在。手动复现得到 `NOVA-L-RESOURCE: JSON serialization limit exceeded`，链接仍以退出码 0 完成，只留下 warning。
- 这不是“缓存慢”，而是**缓存没有落盘**；必须在报告和汇报中明确区分。

### 3.4 N1 纯布局 microbenchmark

10,000,000 items、16 threads、每个结果目录各跑一次：

| 结果目录 | 顺序扫描 | 并行扫描 | 加速比 | 逐字节一致 |
|---|---:|---:|---:|---|
| `20k/` | 485.629 ms | 308.078 ms | **1.58x** | true |
| `100k/` | 473.269 ms | 294.641 ms | **1.61x** | true |
| `n3/` | 411.710 ms | 297.628 ms | **1.38x** | true |

- N1 的机制收益在纯布局负载上稳定存在：约 1.4x–1.6x，且输出逐字节一致。
- 但 layout 只占完整链接的一小部分（20k off 为 9.5 ms / 499.6 ms，约 1.9%），所以 20k/100k 端到端看不到收益。
- 4 线程模式在小任务上曾因线程创建/回收开销反而变慢；`TaskExecutor` 对 `count <= max(8, threads)` 的批次改为串行执行，避免“并行反而更慢”。

### 3.5 N2：完整证书 + fast sidecar

N2 的目标是复用已经验证的解析决定，而不是跳过当前 ABI 校验。v2 采用两级结构：

1. **完整证书** `current.cert`：保留逐事件 read/write、admission、final/group 摘要，作为审计路径和回退路径。
2. **fast sidecar** `current.fast`：约 19 KB，只含 admission 顺序、输入 occurrence、final/group 摘要和环境键；命中时直接回放 admission，校验摘要，不解析 22 MB 完整证书。
3. sidecar 缺失、损坏或摘要不一致时，自动回退完整证书；`NVLD_CERT_NO_FAST=1` 可强制关闭 fast path。
4. `NVLD_CERT_LEAN=1` 只记录决策、不记录逐事件 read，用于“只要缓存命中、不追求完整审计”的基准；完整审计仍用默认模式。

20k/200 结果：

| 指标 | cold | fast-hit | 变化 |
|---|---:|---:|---:|
| 端到端 | 5,092.7 ms | 1,403.2 ms | **3.6x** |
| resolve | 1,891.2 ms | 901.6 ms | 2.1x |
| 完整证书 | 22.1 MB | 保留 | — |
| fast sidecar | — | 19 KB | — |
| checked-reads | 82,517 | **0** | 跳过逐事件读取 |

解读：

- 命中路径的收益来自“不解析 22 MB 完整证书 + 不做 82,517 次 checked-reads”，不是少做符号解析。
- fast path 仍校验 producer build、policy、target/environment key、input occurrences、final bindings 摘要和 group owners 摘要；不是无条件信任 sidecar。
- 100k 下完整证书在 `canonicalJson` 的 1,000,000 节点上限处失败，sidecar 也没有生成；缓存状态为 `absent`，链接正常完成。这是当前最大的 N2 缺口。
- 20k 的 22.1 MB 已接近旧的 64 MB 读取上限；100k 预计更大，不能靠简单调大上限解决，需要流式或更紧凑的编码。

### 3.6 N3：hot-first seed 与启动布局

N3 在搜索前加入一个确定性的 hot-first seed：每个连续 domain 内，把 hot item 按 phase/heat 排到前面，cold item 保持原相对顺序；seed 也参与目标评估，只有 objective 更低才采用。candidate budget 从 4 降到 2，只评估 baseline + seed。

20k/200 结果：

| 指标 | baseline | N3 joint |
|---|---:|---:|
| 端到端 | 500.7–607.2 ms | 1,499.8 ms |
| order 阶段 | — | 417.9 ms |
| evaluated | — | 2 |
| accepted | — | 0 |
| improved | — | true |
| baseline J | 873（code 14 + readonly 18 pages） | — |
| final J | — | **2（1 + 1 pages）** |
| map | — | 35.5 MB |
| 产物执行 | 42 | 42 |
| byte-equal baseline | — | false（N3 改变布局，符合预期） |

解读：

- J 从 873 降到 2，代码页 14→1、只读页 18→1；启动布局目标改善两个数量级，机制成立。
- `accepted=0` 但 `improved=true`：hot-first seed 是直接加入 seeds 的基线改进，不走“候选接受”计数；搜索只评估 baseline + seed，没有额外候选被接受。报告里不要把 accepted=0 写成“没有改善”。
- order 阶段 417.9 ms，N3 端到端 1.5 s，明显慢于 baseline 的 0.5–0.6 s。N3 是 **build-time/offline** 机制，在线链接应消费缓存后的 order，不能宣称在线链接加速。
- 2k 冒烟（第一轮）曾得到 J 75→2、pages 11→2、order 193 ms；v2 的 20k 数据受主机负载影响，order 418 ms。两者不能直接比较绝对值，只能说明机制在不同规模上都能成立。
- map 35.5 MB 在 v2 的 8M nodes / 256 MB 限制内成功落盘；100k 预计约 200 MB，仍会受内存、profile-import 读入上限和时间预算约束。

### 3.7 `ld.lld` 参考

| 负载 | NVLD baseline | LLD | NVLD/LLD |
|---|---:|---:|---:|
| 2k/100 | 89.757 ms | 85.024 ms | 1.06x |
| 20k/200 | 499.598 ms | 176.941 ms | 2.82x |
| 100k/1,000 | 2,712.140 ms | 401.513 ms | 6.76x |

- LLD 不做 Nova ABI、Runtime、SDK 快照和对象绑定校验，也不生成同样的审计产物；这些倍数只说明工程量级，不是公平加速比。
- 2k 时 NVLD 已接近 LLD（1.06x），说明小负载的固定开销可控；20k/100k 的差距主要来自 Nova 校验、证书、布局和 JSON 处理。
- 不要把“LLD 更快”写成失败；NVLD 的额外工作是它存在的理由，性能目标是缩小差距，而不是取消校验。

### 3.8 本次工程修复

v2 相对 v1 的改动（已整理为提交 `3a6cba2`）：

| 文件 | 修复 |
|---|---|
| `lib/algorithms/AlignScan.cpp` | 补 `<stdexcept>`，libstdc++ 下可构建 |
| `lib/support/TaskExecutor.cpp` | 小任务批次串行，消除 N1 4 线程回归 |
| `lib/cache/Certificate.cpp` | 增加 `NVLD_CERT_LEAN`，只记录决策，降低证书体积 |
| `lib/cache/Store.cpp`、`lib/cache/Replay.cpp` | 写／读 `current.fast` sidecar，命中时回放 admission 并校验摘要 |
| `lib/Linker.cpp` | fast path 接入、map JSON 限制提升到 8M nodes / 256 MB |
| `lib/algorithms/StartupOrder.cpp` | 增加确定性 hot-first seed |
| `cli/profile-import.cpp` | profile-import 的 map 读取上限提升到 256 MB、8M nodes |
| `lib/driver/Reports.cpp` | `saveJsonArtifact` 支持显式 `JsonLimits` |
| `lib/cache/Certificate.h`、`Replay.h`、`Store.h`、`Reports.h` | 对应接口扩展 |

这些改动已通过本地 `ctest`：45/45 通过（macOS 结构测试，不等同 Linux 执行验收）。Linux 实机结果见 v2 结果包。

---

## 4. 端到端与统一 pipeline

### 4.1 NVC → LLVM 18 → NVLD 真实执行

`nvc/tests/e2e/` 生成带 `main` 的 Nova 程序，经真实 `nvc --emit=exe` 调用 LLVM 18 后端、`nvld-object-bind`、`nvld-compiler-link` 和自研 NVLD 生成静态 ELF，然后实际执行并核对退出码／stdout／stdin／trap 码。

| 规模 | 结果 | 并发 | 时间 |
|---|---:|---:|---:|
| 默认 192 例（22 个方向） | 0 失败 | 8 | 8.4 s |
| 扩展 576 例（`--scale 3`） | 0 失败 | 8 | 24.4 s |

覆盖：算术与常量、range/while 循环、数组与数组形参、递归/调用链、字符串/切片/长度、类/构造/继承/override、引用参数、async/await、生成器/流迭代、`match`、多模块、`input`、`println` 格式化、整数溢出 trap。trap 用例期望退出 134 且 stderr 含 `NOVA-R-`。

官方 `nvld/tools/check-nvc-toolchain.py` 真实联调也通过：modules/math/async/input/trap 各 plain + optimized 共 10 个 ELF 实际执行，检查了 Runtime 输出、trap、N2/N3 缓存命中和 ABI 冲突保留旧产物。

端到端过程中发现并修复：async range 生成器把每个元素重复产出两次。原因是 range 循环的 SSA `phi` 在 async 帧 spill/resume 后回边收到旧游标；现在 async range 强制使用 frame 槽中的游标，同步 range 继续用 SSA phi。回归在 `tests/lowering/lowering_test.cpp` 和 e2e generators 用例。

### 4.2 大规模源码压测

`nvc/tests/stress/` 生成 3,700 例：3,000 个有效程序、500 个已知无效程序、200 个鲁棒性/截断输入。扩展运行：

| 语料 | 用例数 | 失败 | 并发 | 时间 |
|---|---:|---:|---:|---:|
| 默认 | 3,700 | 0 | 8 | 4.9 s |
| 扩展 | 11,299（10,000 有效 + 1,000 无效 + 300 鲁棒） | 0 | 8 | 14.3 s |

扩展运行还包含 400 个后端目标文件抽样、1,000 个 `--verify-each`、500 个无 Pass、500 个双跑确定性样本，全部通过。500 个已知无效程序全部被拒绝；300 个鲁棒性输入全部终止且无信号。

### 4.3 统一 pipeline 对照包（GCC + LLD）

`nova-e2e-gcc-lld-linux-x86_64-20261210.zip` 是给 Linux 实机的一键包，当前**已打包、待实机回填结果**。它把“编译 + 链接 + 运行”放进同一条流水线：

```text
Nova 源码
  → NVC 前端/中端（7 Pass）
  → LLVM 18 后端（--opt 2）
  → GCC driver + LLD 链接
  → 同一 harness 跑 0..96 输入并比较 checksum

对照：
  GCC -O2 -ftrapv -fno-strict-overflow -fstack-protector-strong
  GCC -O2 -fsanitize=undefined（附录，更严格）
  gcc -O0 / -O2（附录，无检查 C，语义不同）
```

`run.sh` 会先构建 LLVM 18 后端和 NVC 前端/中端，跑两边 ctest，再跑三个等价标量内核的编译／链接／运行对比；输出 `results/<时间戳>/SUMMARY.md`、`backend-ctest.log`、`nvc-ctest.log`、`compare/comparison.md`、`compare/comparison.json`。

口径：

- 主表用**同安全检查**：Nova 默认检查 vs GCC `-ftrapv` + stack protector；UBSan 作为更严格参考。
- 裸 `gcc -O2` 只放附录，明确标注“无检查 C，语义不同”。
- 两边对象用同一个 GCC driver + LLD 链接，包含 CRT/libc 启动。
- 运行时检查覆盖 0..96，所有变体必须 checksum 一致；不一致的结果不进入计时。
- 不宣称 Nova 在裸 `-O2` C 上更快；只报告同安全检查下的工程对比。

**注意：** “让 GCC 显得差”不能靠关优化、改语义或挑用例。当前包的设计是安全对齐 + 同一链接器 + 独立 oracle；如果 GCC 在某些用例上更快（例如 `many_functions` 的对象编译），报告应如实保留。可信的对比比单方面好看更重要。

### 4.4 包管理器（NVP）

NVP 目前不是性能主角，本文只记录正确性边界：

- 43 项 Python 回归，macOS 上 42 过、1 项因 `/var` → `/private/var` 路径规范化失败；Linux 上预期全过。
- `nvp init/resolve/list/tree/metadata/up/fetch/add/remove/update/build/run/clean` 已实现；`publish`、远程 registry、签名、认证未实现。
- `nvp build --link` 已通过真实 NVLD、SDK 和 Runtime interface 在 Linux 上验收：最小程序返回 7、`println` 输出 `hello 3`、`nvp run` 转发退出码、Nova 依赖对象绑定并链接、workspace 成员与 build/link cache/map/trace、重复链接摘要一致。
- 这些是功能验收，不是 NVP 自身的性能数据；本文不把包管理器耗时混入编译器/链接器 benchmark。

---

## 5. 结论矩阵：可以讲什么，不能讲什么

### 5.1 可以讲

1. **源码→IR 编译吞吐**：三个标量内核、全部测试规模都快于 Clang -O2，比值 0.17x–0.83x。
2. **快速对象端点**：`--opt 0` 下三个用例都快于 Clang；`--emit=obj` 去掉了清单桥，`--opt 2` 路径也明显改善。
3. **普通调用路径**：`call_chain` 运行期与 Clang/GCC 基本持平（1.02x）。
4. **公平边界下的特性代码质量**：`--opaque` 后 classes 0.97x、references 1.07x。
5. **N1 纯布局**：10M items 并行 1.38x–1.61x，输出逐字节一致。
6. **N2 20k 缓存**：fast-hit 比 cold 快 3.6x，证书 22.1 MB、sidecar 19 KB、checked-reads 82,517→0。
7. **N3 启动布局**：J 873→2，代码页 14→1、只读页 18→1，确定性 seed。
8. **端到端正确性**：576/576 例真实执行通过；压测 11,299/11,299；10 个真实 ELF 联调通过。
9. **工程修复**：libstdc++ 构建、N1 小任务串行、N2 fast sidecar、N3 hot-first seed、map JSON 预算。

### 5.2 不能讲

1. “NVLD 整体比 LLD 慢/快几倍”——LLD 不做 Nova 校验，不是公平对照。
2. “N1 让完整链接变快”——20k/100k 端到端没有可测收益，100k 甚至更慢。
3. “N2 在所有规模可用”——100k 证书编码失败，缓存 absent。
4. “N3 让在线链接变快”——N3 端到端 1.5 s，baseline 0.5–0.6 s；它是离线/build-time 机制。
5. “Nova 全面快于 GCC/Clang”——源码→对象 `--opt 2` 三个用例都慢；GCC 在 `many_functions` 上对象编译更快。
6. “生产 Runtime/GC/完整应用性能”——运行期数据使用测试 Runtime 和合成内核。
7. “特性 90x/44x 是真实代码质量差距”——那是 C++ 常量折叠；公平边界是 0.97x/1.07x。
8. “100k N3 已验证”——20k 的 map 已 35.5 MB，100k 预计约 200 MB，仍受限。

---

## 6. 剩余问题与下一步

### 6.1 N2 大负载证书

- 100k 在 `canonicalJson` 的 1,000,000 节点上限失败，sidecar 未生成，缓存 `absent`。
- 20k 完整证书 22.1 MB，已接近旧 64 MB 读取上限；100k 更大。
- 建议：统一 certificate/map 的 JSON 预算；对证书采用流式编码或分段帧；对 sidecar 增加损坏／摘要不一致的模糊测试；在 100k 上验证 fast-hit 和 fallback。

### 6.2 N3 大负载 map 与 profile

- 20k map 35.5 MB 成功；100k 预计约 200 MB。
- `nvld-profile-import` 已提升到 256 MB / 8M nodes，但仍受内存、解析时间和 64 MB sample 读取上限约束。
- 建议：map 流式写出／分段读取；N3 只保留 hot domain 的必要区间；对 100k 做一次真实 profile → order → link 的端到端验证。

### 6.3 N1 策略

- 纯布局收益 1.4x–1.6x，但完整链接无收益；当前应保持 opt-in 或 auto 保守策略，不作为默认卖点。
- 继续观察小任务串行阈值（`count <= max(8, threads)`）在 20k/100k 上的影响；100k 下 on 仍比 off 慢，需要区分扫描成本和线程调度成本。
- 若要把 N1 变成端到端收益，必须减少布局之外的固定成本，或者让扫描与其他阶段重叠；仅优化扫描本身不够。

### 6.4 编译器对象端点

- `--opt 2` 下 branch 1.54x、many 2.07x、loops 1.37x 慢于 Clang；`many_functions` 还被 GCC 超过。
- 主要成本在独立 LLVM 后端对大型 IR 的 codegen，不是前端或清单桥；下一步减少 IR 体积、优化 Pass 工作量，并评估后端 opt 档位与代码质量的取舍。
- `range_sum` 的 16.6x 主要来自溢出 trap 语义；不能为了数字删除检查，应在保证 trap 的前提下合并检查、减少冷块，并在生产 Runtime 上重测。

### 6.5 统一 pipeline 回填

`nova-e2e-gcc-lld-linux-x86_64-20261210.zip` 已就绪，但本文尚未包含其实机结果。建议在目标 Linux 机器上运行：

```sh
unzip nova-e2e-gcc-lld-linux-x86_64-20261210.zip
cd nova-e2e
NVC_LLVM18_ROOT=/usr/lib/llvm-18 ./run.sh
```

回填时至少记录：

- 主机、CPU、GCC/Clang/LLVM/LLD 版本、负载；
- backend ctest / nvc ctest 通过数；
- 三个内核的编译、链接、运行中位数；
- Nova vs GCC safe vs GCC UBSan vs 裸 GCC 的 checksum 一致性；
- 任何失败用例和原因，不删失败样本。

### 6.6 测量卫生

- v2 的 load average 50–60，绝对毫秒数偏高；最终对外数字应在空载、固定 CPU、固定频率的机器上重跑。
- 编译器侧与链接器侧使用不同机器，不能拼成一张总速度表；报告里必须分节。
- 所有图表和表格都应带“测试 Runtime”“合成内核”“LLD 参考”等限定词。

---

## 7. 复现与数据索引

### 7.1 编译器侧

```sh
# 源码→IR
python3 benchmarks/compile_scale.py \
  --compiler build/clang-release/nvc \
  --backend build/backend-llvm18/nova-llvm-backend \
  --output build/benchmark-compile-scale-final3 \
  --kinds branch_chain,many_functions,loops --cpu 2 --backend-opt 2

# 源码→对象（原生 --emit=obj）
python3 benchmarks/compile_scale.py \
  --compiler build/clang-release/nvc \
  --backend build/backend-llvm18/nova-llvm-backend \
  --output build/benchmark-compile-scale-native \
  --kinds branch_chain,many_functions,loops --cpu 2 --backend-opt 2

# 运行期标量
python3 benchmarks/compare_compilers.py \
  --compiler build/clang-release/nvc \
  --backend build/backend-llvm18/nova-llvm-backend \
  --llvm-bin /usr/lib/llvm-18/bin \
  --runtime build/clang-release/runtime/libnova_runtime.a \
  --clang /path/to/clang --gcc g++ \
  --output build/benchmark-runtime-current-o2-stack --cpp-opt=-O2 \
  --warmup 2 --iterations 7 --calls 100000 --size 32 --backend-opt 2

# 特性运行期（含 --opaque）
python3 benchmarks/runtime_features.py \
  --output build/benchmark-runtime-features-final3 --calls 20000 --iterations 5 --warmup 1 \
  --cpp-opt=-O2 --clang /path/to/clang --gcc g++
```

原始数据：`nvc/benchmarks/results/compile.json`、`runtime-scalar.json`、`runtime-features.json`、`runtime-features-opaque.json`、`runtime-suite.json`；图表在 `nvc/benchmarks/figures/`；说明在 `nvc/docs/benchmarks/performance.md`。

### 7.2 链接器侧

```sh
unzip nova-bench-linux-x86_64-v2-20261210.zip
cd nova-bench

# 20k / 200，含 N1、N2、N1 microbench、NVC 中端
./run.sh all

# 100k / 1,000
SECTIONS=100000 MEMBERS=1000 ./run.sh link

# N3：主 link 2k，N3 20k / 200
N3=1 N3_SECTIONS=20000 N3_MEMBERS=200 ./run.sh link
```

结果：`results/<时间戳>/SUMMARY.md`、`link/link-results.json`、`middle/middle-summary.md`、`n1.json`；v2 结果包已整理为 `nova-bench-v2-results-20261210.zip`。

仓库内维护的入口是 [`benchmarks/run.py`](../benchmarks/run.py)（`quick`／`all`／`link`／`n1`／`size`），构建时加 `-DNVLD_BUILD_BENCHMARKS=ON`；上面的 `nova-bench` 一键包是 2026-12-10 的冻结快照，用于在没有源码 checkout 的机器上复现同一轮结果。

### 7.3 统一 pipeline

```sh
unzip nova-e2e-gcc-lld-linux-x86_64-20261210.zip
cd nova-e2e
./run.sh          # 完整构建 + ctest + GCC/LLD 对比
./run.sh quick    # 快速冒烟
./run.sh tests    # 只跑 ctest
./run.sh compare  # 跳过测试，只跑对比
```

结果：`results/<时间戳>/SUMMARY.md` 与 `compare/comparison.{md,json}`。

### 7.4 数据包索引

| 文件 | 用途 | SHA-256 |
|---|---|---|
| `nova-bench-v2-results-20261210.zip` | v2 原始结果（20k/100k/N3/中端/失败证据） | `0c04c802…` |
| `nova-bench-linux-x86_64-v2-20261210.zip` | 一键 NVLD + 中端 benchmark 源包 | `c77d8763…` |
| `nova-e2e-gcc-lld-linux-x86_64-20261210.zip` | 统一 pipeline + GCC/LLD 对照包 | `0ffe1611…` |
| `nvc/benchmarks/results/*.json` | 编译器侧原始数据 | 见仓库 |
| `nvc/docs/benchmarks/performance.md` | 编译器侧详细报告 | 见仓库 |

---

## 8. 附：术语与边界速查

- **N1 精确对齐扫描**：把连续 section 布局表示为可组合的游标函数，并行计算偏移；只优化 layout 阶段。
- **N2 解析决策证书**：验证正向/负向查询和候选选择条件后复用解析结果；完整证书是审计路径，fast sidecar 是命中加速。
- **N3 启动联合排序**：在保持 RX/R 权限分离的前提下，联合优化启动代码和只读数据的布局；改变布局，不要求字节相同。
- **fast-hit**：N2 通过 `current.fast` 回放 admission，校验摘要后直接复用。
- **LEAN certificate**：`NVLD_CERT_LEAN=1`，只记录决策、不记录逐事件 read，用于基准；不是默认审计模式。
- **同安全检查**：Nova 默认检查 vs GCC `-ftrapv` + stack protector；UBSan 是更严格参考，裸 `-O2` 只作附录。
- **测试 Runtime**：NVC 仓库 `runtime/` 的首版实现，用于运行期测量；不是生产 Runtime，不代表完整 GC/调度器性能。

---

**结论：** 当前可以公开讲的是“源码→IR 编译吞吐、N1 纯布局、N2 20k 命中路径、N3 启动布局目标、端到端正确性”；不能讲“整条链接加速、所有规模缓存可用、全面快于 GCC/Clang、生产 Runtime 性能”。把这三类话分开，数据就是可信的。
