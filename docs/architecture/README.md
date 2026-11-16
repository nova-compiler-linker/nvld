# NVLD 完整架构设计

状态：完整系统设计规格，作为持续实现依据；实际落地与检查范围见[实现记录](../implementation-status.md)，不以本设计的要求清单作为完工声明。研究动机和 N1–N3 的 A→B 推导以 [研究设计](../research.md) 为准。

## 1. 文档导航与规范优先级

| 文档 | 负责的决定 |
| --- | --- |
| 本文 | 总体结构、调用生命周期、阶段产物、公共 API、模块依赖和并行模型 |
| [输入与解析](01-input-and-resolution.md) | 请求／SDK、ELF／归档模型、符号状态转移、COMDAT、归档组和 Nova ABI |
| [镜像与目标](02-image-and-target.md) | 特殊节、合成资源、TLS／IFUNC、输出布局、重定位、ELF 写出与发布 |
| [三项创新集成](03-research-integration.md) | N1 纯函数扫描、N2 证书与恢复、N3 profile／搜索，以及 LLD 适配 |
| [编码规格](04-implementation-plan.md) | 文件划分、约 25k 预算、完整实施依赖、完成标准与外部交接 |
| [LLD 参考记录](lld-reference.md) | 固定源码、借鉴点与主动不采用的复杂度 |
| [工程契约](../engineering-contract.md) | 已有机器协议、ABI 记录和完整工具链交付需求 |

需求冲突时：用户已经确定的完整交付和三项创新优先；本目录决定实现机制，工程契约决定外部协议，研究设计保留研究问题与验收口径。本目录对原契约的必要细化在具体章节标明；不存在让实现自行猜测的“双重语义”。

本设计不要求复刻全部 LLD 功能。完整性针对 Linux x86-64 固定 GNU 静态 SDK、Nova／C++ 包和三项创新，功能矩阵见编码规格。阶段检查点不改变最终交付范围。

## 2. 架构决定

| ID | 固定决定 | 原因与影响 |
| --- | --- | --- |
| A01 | C++17，独立 `nvld_core`，不链接 LLVM／LLD 库 | 参考成熟架构，核心与工具链通过 ELF、JSON 和 ABI 记录交接 |
| A02 | 一次调用一个 `LinkSession`，无可变全局状态 | 支持测试、嵌入、取消；跨调用只通过有版本的缓存文件交接 |
| A03 | 不可变输入快照＋整数 ID＋顺序表 | 地址和 ID 不依赖工作线程完成顺序；原始 ELF 字节不被修补 |
| A04 | 单一解析提交线程，准备与纯计算可并行 | 把符号／COMDAT 的顺序语义与 N1 并行计算分开 |
| A05 | 所有符号选择通过 `ResolutionEngine`，见证经统一观察接口产生 | N2 不靠事后推测依赖；每次状态转移有唯一实现 |
| A06 | 不做普通 section GC、ICF、字符串去重、通用脚本和改变长度的指令优化 | 保留所有已纳入对象的分配节，除 COMDAT／排除节等规定丢弃；保证大小冻结可解释 |
| A07 | 固定 SDK 中必要的 TLS 转换采用等长指令重写 | 接受 PIC 原生目标时可能需要；重写预先规划，布局阶段不再改变代码大小 |
| A08 | 资源扫描先于大小冻结，N3 先于最终布局，N1 仅分配固定 run | 防止 GOT／IFUNC／展开资源迟到而使地址循环失效 |
| A09 | 所有地址通过 `AddressMap`，所有写入通过互斥的 `PatchPlan` | 普通节、重写的展开记录、TLS 坐标和文件偏移使用同一来源 |
| A10 | 主产物原子替换，报告／缓存独立降级 | 发布失败保留旧可执行文件；链接成功后缓存失败不改变成功状态 |
| A11 | 默认严格 Nova ABI；原生辅助代码需显式标记 | 避免缺元数据对象冒充受管包；不从机器码猜字段布局 |
| A12 | 三项创新独立配置，共享普通数据模型，不依赖彼此开启 | 可单独移植 LLD，也可分别消融 |

图示：[可编辑源文件](pipeline.drawio)，[预览](pipeline.png)。图中 N2 位于解析边界，N3 产出顺序，N1 消费固定顺序；缓存与 profile 不改变前端语义。

## 3. 一次调用的完整生命周期

| 阶段 | 调用 | 产物 | 提交后不变量 |
| --- | --- | --- | --- |
| P0 规范化 | `normalizeRequest` | `NormalizedRequest`、`SdkRecipe`、`EffectiveOptions` | 路径、角色、目标、输出别名及所有有效选项已固定 |
| P1 快照与索引 | `snapshotInputs`、`indexInputs` | `InputStore`、`InputGraph` | 输入摘要核验，归档容器结构合法，快照不再变化 |
| P2 对象准备 | `prepareExplicitObjects` | `PreparedObject` 表 | ELF 结构与本地索引合法，尚未修改全局符号表 |
| P3 解析或复用 | `resolveOrReplay` | `ResolvedLink`、候选证书 | 输入成员、组去留、定义来源与需求闭包固定 |
| P4 Nova 约束 | `validateNova` | `ValidatedProgram` | 入口、包／模块身份和当前真实提供者的 ABI 已匹配 |
| P5 资源与特殊节 | `planResources` | `ResourcePlan`、`SectionMapSeed` | GOT、IPLT、TLS、展开及等长重写的全部资源与字节数已确定 |
| P6 输出配方与排序 | `buildImageRecipe`、`chooseOrder` | `FrozenImageRecipe`、`SectionOrder` | 输出节分类、权限、固定约束与 N3 顺序固定，大小不可再改 |
| P7 定址 | `assignImage` | `ImagePlan`、`AddressMap` | N1 或顺序路径已分配所有地址、文件范围、程序头与节头 |
| P8 定址后内容 | `materializeFixups` | `PatchPlan`、`MaterializedTables` | 重定位、EH 索引、边界符号与所有补丁有效，区间无冲突 |
| P9 写出与校验 | `writeAndInspect` | 私有完整 ELF、产物摘要 | 独立复读头／节／段与规划一致，入口与文件权限可接受 |
| P10 发布 | `publishExecutable` | `LinkResult` | 同目录原子改名成功；随后尽力发布证书和辅助报告 |

`planResources` 可以解析本地特殊节并计算资源，但不能抽取新成员或增加语义根。可能产生运行时符号需求的规范化工作必须在 P3 的对象激活过程中完成；P5 遇到未登记需求视为内部阶段错误，不能偷偷重新开启解析。

P5 与 P6 分开：资源的集合与大小不依赖 N3 顺序；N3 的候选评估调用纯布局器计算真实地址。最终选择完成后再生成唯一正式 `ImagePlan`，避免试探布局污染正式状态。

## 4. 会话与阶段所有权

```cpp
struct LinkSession {
  EffectiveOptions options;
  InputStore inputs;
  NamePool names;
  ObjectStore objects;
  DiagnosticEngine diagnostics;
  TaskExecutor executor;
  CancellationToken cancellation;
  ResourceAccounting resources;
  TraceRecorder trace;
};

Result<NormalizedRequest> normalizeRequest(const RequestDocument&);
Result<ResolvedLink> resolveOrReplay(LinkSession&, const InputGraph&);
Result<ValidatedProgram> validateNova(LinkSession&, ResolvedLink&&);
Result<ResourcePlan> planResources(LinkSession&, const ValidatedProgram&);
Result<FrozenImageRecipe> buildImageRecipe(const ValidatedProgram&,
                                         const ResourcePlan&);
Result<OrderResult> chooseOrder(const FrozenImageRecipe&, const StartupProfile*);
Result<ImagePlan> assignImage(const FrozenImageRecipe&, const SectionOrder&,
                              const LayoutOptions&);
Result<PatchPlan> materializeFixups(const ValidatedProgram&, const ImagePlan&);
Result<LinkArtifact> writeAndInspect(const ImagePlan&, const PatchPlan&,
                                    OutputSink&);
```

以上为接口规格，`Result<T>` 持有值或 `Failure`，不通过空指针表达失败。拥有关系使用值或 `unique_ptr`；只读参数使用 `const&`／自有 C++17 `ArrayView`。公共头文件不暴露内部容器实现。阶段产品可移动、不可复制大块输入；生产代码不依赖 `std::span`、C++20 ranges 或 RTTI 驱动的多层继承。

`ResolvedLink` 只保存成员／符号决定及当前对象引用。布局信息位于后续产品，不回填其中。`ValidatedProgram` 由移动语义封装解析结果与 ABI 结果，禁止绕过 P4。`FrozenImageRecipe` 用构造器检查保证大小冻结，不允许写出器修改它。

`AddressMap` 和最终符号值由 P7/P8 计算。解析阶段的“已定义”只表示来源确定，不表示已有虚址。N2 恢复绝不反序列化 `ImagePlan`。

## 5. 稳定身份与存储

运行时 ID 均为带标签的 `uint32_t`，使用显式无效值；达到容量上限报资源错误，不截断。

| 标识 | 含义与分配时机 |
| --- | --- |
| `SnapshotId` | 按规范化物理输入首次出现次序分配；相同物理文件只读一份快照 |
| `InputOccurrenceId` | 输入图中的一次出现；同一归档在不同位置有不同出现 ID |
| `ObjectKey` | 显式对象出现位置，或归档出现位置＋成员序号／可验证身份；准备期间使用 |
| `ObjectId` | 对象正式进入链接时按提交顺序分配 |
| `InputSectionId` | 按对象进入次序及原始节索引分配；对象内部仍保留 ELF 原索引 |
| `SymbolId / NameId` | 全局名在提交线程首次遇到时驻留；局部符号使用对象＋原始索引 |
| `OutputSectionId / SyntheticId` | 先按固定配方生成，再按确定排序编号 |
| `ReasonId / EventId` | 解析与诊断中的稳定因果记录；以当前执行事件序号排序 |

持久证书和 profile 使用 `ObjectKey`／原始索引等可重新验证的键，不保存这些运行时 ID。符号名按原始字节比较；Nova 显示名称与原生链接名称分别保存，不做 Unicode 名称归一化。

输入范围使用 `ByteRange{SnapshotId,offset,size}`。所有切片均由受检接口创建；快照存储持有字节直到 P10 结束。顺序表允许扩容，但产品只存 ID，不保存会因 vector 扩容失效的元素指针。`NamePool` 提供生命周期稳定的字符串视图，hash 表只负责查找，输出不能依赖其遍历顺序。

## 6. 并行模型与确定性

唯一全局语义写入者是解析提交线程。工作线程可以执行显式对象准备、文件摘要、N1 块归约／回填、独立重定位求值和不重叠文件区间写入。

| 并行任务 | 允许写入 | 汇合与诊断规则 |
| --- | --- | --- |
| 输入读取／对象准备 | 任务独占缓冲、局部解析表与诊断 | 按输入位置接收；未被语义访问的归档成员错误不提前暴露 |
| N1 | 任务分配到的私有块地址数组 | run 完成后统一提交；失败走有序错误定位 |
| N3 候选 | 私有试探顺序和纯布局结果 | 按固定候选顺序比较固定点目标，不按完成次序挑赢家 |
| 重定位求值 | 私有 `Patch` 与局部错误 | 汇总排序、检查补丁互斥后才写出 |
| 文件写出 | 唯一归属的输出切片 | 先完整预留文件并清零；所有任务汇合后复读 |

`TaskExecutor::parallelFor(range, fn)` 不允许任务捕获可变全局符号表。任务资源与会话生命周期一致，失败或取消先停止派发并 join，再释放输入。工作线程不抛异常跨线程传播；错误收集到任务结果，`bad_alloc` 在最外层统一转为资源错误。

诊断排序键为 `(phase,input occurrence,member ordinal,section index,offset,code,local sequence)`。需要“第一个错误”时按该键选择。取消与资源耗尽可提前结束，但不能发布半成品。

默认线程数为 `min(max(hardware_concurrency,1),16)`，可显式覆盖。线程数、N1 阈值等只影响执行方式；N3 搜索预算按候选数量计而非墙钟，保证同配置可复现。

## 7. 模块依赖方向

`support` 是底层基础；`format` 只依赖 support；`input` 依赖 format；`resolve` 依赖 input；`nova` 消费 resolve；`image` 消费输入模型和解析结果；`amd64` 为 image 提供目标规则；`research` 中的三个子模块分别依赖明确的窄接口。CLI 只组装会话和产品，不包含解析选择、布局公式或重定位分支。

禁止 `input → resolve` 反向调用，归档准备返回局部声明而不是直接注册全局符号。禁止 `writer → resolver` 或 `writer → layout`，写出器只消费完整计划。目标模块不访问 JSON，也不自行打开输入文件。

避免 `image ↔ amd64` 链接循环：通用规则类型与 `TargetRules` 接口放在 `include/nvld/target/`，AMD64 实现只返回表达式、资源请求和等长改写模板；image 调用接口并统一管理资源与地址。

N1 放在可独立编译的纯算法单元；N3 的核心只见节约束、大小、对齐及 profile；N2 通过 `ResolutionObserver` 观察和 `DecisionReplayer` 恢复。LLD 适配器依赖其自身对象模型，不把 LLD 类型带入 NVLD 的公共头。

## 8. 配置、错误与产物事务

基础请求与结果延续工程契约 schema 1。新增优化配置只放在已有 `extensions.nvc-2.0-static-link` 内，协议细节见研究集成规格。未知必需能力拒绝；不能读取隐式环境变量改变目标 SDK 或链接行为。

`Failure` 包含阶段、分类和一个或多个结构化诊断；退出码沿用 2／4／5／6／7。缓存未命中是正常分支；profile 与本次输入不匹配在显式开启 N3 时是输入错误；内部不变量破坏是 6。禁止 `exit()`、`abort()` 和 LLVM 式 longjmp 作为可恢复库错误路径。

主产物事务覆盖临时文件、独立复读、摘要、执行位与原子改名。进程崩溃可留下随机私有临时文件，但旧目标不被截断。P10 后的缓存／trace／map 使用各自原子文件；失败产生诊断 warning 并记录辅助状态，不撤销已发布主产物。机器结果只向 stdout 写一次完整 JSON。

## 9. 当前已固定与环境待物化项

本目录固定算法与系统接口，编码不再需要决定归档语义、地址坐标、TLS 模型、IFUNC 生命周期或 N3 的实际布局计算方式。

SDK 具体文件摘要、LLVM／GNU 工具构建产物、Linux 运行器和 benchmark 采样属于实现／实验环境的待物化数据。固定目标配置为 `sdk-linux-x86_64-gnu-v1`，参考 Debian 12 GCC 12／glibc 2.36；实际镜像通过描述符和摘要绑定，不能用宿主 macOS 库替代。环境清单变化不允许绕过本文的需求处理规则。
