# N1／N2／N3 的系统集成规格

创新推导与研究验收见研究设计。本文件固定可编码接口、持久格式、策略边界和 LLD 适配，暂不执行性能实验。

## 1. 协议与配置

基础 schema 1 不变，优化配置位于 `extensions.nvc-2.0-static-link.optimizations`。驱动只在 capabilities 声明相应能力时发送设置：`nvld-align-scan-v1`、`nvld-resolution-certificate-v1`、`nvld-joint-startup-order-v1`。

```json
{
  "alignment-scan": {"mode":"auto", "block-size":4096, "min-sections":16384},
  "resolution-cache": {"mode":"read-write", "directory":"cache/nvld"},
  "startup-order": {
    "mode":"joint",
    "profile":{"path":"profiles/startup.json","digest":"sha256:<hex>"},
    "candidate-budget":4096,
    "lambda":1,
    "mu":0,
    "max-growth-bytes":65536
  }
}
```

数字是可执行默认配置，尚未性能调优；不预设它们最佳。N1 默认 auto，N2 默认 off，N3 默认 off。完整交付提供全部三项能力，默认关闭不代表未实现。设置缺失使用确定默认值；显式 mode 无法满足时不能静默忽略。

N1 mode 为 off／on／auto，on 强制对所有合格 run 使用扫描但不扩大合法范围。N2 为 off／read-only／read-write／refresh；refresh 跑完整解析并更新证书，提供完整结果对照。N3 为 off／joint，joint 必须提供有效 profile。路径均按请求 base-dir 解析，profile 摘要与普通输入同样核验。

资源和观测设置纳入 trace，只有会改变解析规则的选项进入 N2 环境键。N3 顺序、线程数、N1 块长不改变 P3 解析语义，因此不因这些参数改变而无理由使 N2 失效。

## 2. N1 的纯算法接口

```cpp
struct AlignItem { InputSectionId id; uint64_t alignment, size; };
struct AlignTransform { WideUInt a, b, c; };
struct LayoutRun {
  OutputSectionId output;
  uint64_t initialOffset;
  ArrayView<const AlignItem> items;
};
struct RunPlacement {
  std::vector<uint64_t> inputOffsets;
  uint64_t endOffset;
};
Result<AlignTransform> compose(AlignTransform first, AlignTransform second);
Result<RunPlacement> scanRun(const LayoutRun&, const ScanOptions&, TaskExecutor&);
Result<RunPlacement> sequentialRun(const LayoutRun&);
```

`WideUInt` 在 Clang／GCC 宿主采用受检 `unsigned __int128`，不暴露在机器协议。组合方向固定为 first 后 second，单位 `(1,0,0)`，归一化采用研究设计公式。`alignment` 由 reader 保证为有效二的幂。

run 中不含脚本命令、关联排序或目标特殊处理项，全部 `size` 已冻结。N1 不访问全局符号表、profile、文件系统或输出缓冲。算法用私有 scratch 保存块摘要与回填结果；并行度只改变任务分配。

内部步骤：按固定 B 切块 → 各块有序归约 → k 块有序 exclusive scan → 将前缀作用于 initialOffset → 块内顺序回填 → 汇合。中间溢出或无法表达时，对该 run 调用原顺序路径，保留原有错误与源位置。scratch 分配失败在 auto 可退回低内存顺序实现；on 模式同样可保持语义但在 trace 标明资源回退。

run 缓存不跨链接持久化；N3 改变顺序、大小／对齐变化或当前输出节起点坐标变化都会生成新 run。普通未改写 chunk 可连续扫描；EH、TLS、关联节和 synthetic 作为显式 barrier 或单独的顺序布局项。

观测项：eligible／scanned／fallback section 数、run／block 数、归约／scan／回填时间和 scratch bytes。关闭 N1 时使用同一 `LayoutRun` 的顺序实现，结果仍经相同提交接口。

## 3. N2 的观察、证书与回放

### 3.1 决策读取接口

所有影响 P3 状态转移的读取必须经过以下逻辑接口，核心实现可以内联，但不得另开未观测的候选选择路径：

```cpp
struct ResolutionObserver {
  void onRead(const ResolutionRead&);
  void onDecision(const DecisionRecord&);
};
struct ResolutionRead {
  EventKey event;
  ReadKind kind;
  StableReadKey key;
  CanonicalValue observed;
};
struct DecisionRecord {
  EventKey event;
  StableTrigger trigger;
  std::vector<ResolutionRead> reads;
  std::vector<StableStateWrite> writes;
};
```

`ReadKind` 至少包含 `ArchiveCandidates`、`SymbolState`、`GroupOwner`、`ObjectShape`、`CandidateEligibility`、`InputPosition`、`SyntheticReservation`。准备错误若被语义查询读取，也必须阻止证书命中；不缓存失败解析。

`ArchiveCandidates` 的值包含完整有序候选与空列表；`CandidateEligibility` 包含探测过但未入选成员实际读取的定义／组信息。因此证书不只记录最终选中对象：探测后跳过的候选如果改变资格，也能使验证失败。

### 3.2 稳定键与解析摘要

`PersistentObjectKey` 包含输入出现位置、对象／归档类型、成员名／序号与当前目录身份校验字段。持久成员偏移只可作提示，绝不能直接读取；读取前从当前归档表定位并验证身份。

`ResolutionShape` 记录：原节索引与 group／exclude／分配类别、全局定义的原符号索引与声明顺序、名字／binding／visibility／type／defined-kind、COMMON 大小与对齐、原始组关系、保留需求的源节与原 relocation ordinal／目标身份，以及 EH／TLS 规范化参与解析的模板类型和约束字节。

普通代码内容、符号数值／大小和 relocation 字段位置只在不影响解析决定时允许从 shape 排除；当前地址、字段 offset、输入字节始终从本次对象读取。 当前 shape v2（解析策略 v4）对含 GD／LD／TLSDESC 规范化的对象额外绑定所有分配节的控制字节、大小／对齐以及符号值／大小与重定位字段，保守验证模板及函数区间；这类对象本身的机器码编辑会使证书失效。普通对象仍可排除不参与解析的代码值与位置。如果局部符号索引或需求顺序变化而无法稳定重映射，保守失效。

ABI payload 不放进复用结果替代当前校验；它的变化由 P4 处理。若以后某个 ABI 字段参与 P3 的选择，该字段必须同步加入 shape 并升级策略版本。

### 3.3 环境键与输入摘要的区别

环境键绑定构建身份、certificate schema、解析策略、目标、ABI 家族、顺序语义、组结构、角色、入口根和 SDK 的语义配方。请求中的内容 digest 用于核验当前文件，不能直接全部并入环境键，否则函数体变化必然失效，N2 失去意义。

SDK 的语义键包含目标、库／CRT 顺序、Runtime 身份和合成符号配方，文件内容摘要作为本次快照验证资料单独保存。SDK 归档内容变化允许进入查询验证，不能因为描述符中的 digest 更新就把变化误判为完全相同，也不能把必要的语义字段变化漏掉。

输出路径、临时路径、explain 查询和线程数不属于符号解析键。影响最终 ELF 的配置仍由当前 P5–P9 使用，不靠 N2 保存旧产物。

### 3.4 证书逻辑格式

```text
固定 48 字节帧头：
  [0,8)   ASCII "NVRCERT1"
  [8,16)  little-endian u64 payload byte length
  [16,48) SHA-256(payload bytes)
后接 UTF-8 JCS JSON payload，禁止尾随字节。
```

payload 的 schema=1，必需顶层字段为 `schema`、`producer-build`、`policy-version`、`target-key`、`environment-key`、`coverage`、`input-occurrences`、`object-shapes`、`reads`、`decisions`、`admitted-order`、`group-owners`、`final-bindings`、`reference-origins` 和 `diagnostic-events`。不接受未知必需字段或重复键。

| 表／记录 | schema 1 的逻辑字段 |
| --- | --- |
| input occurrence | id、kind、ordered-path-key、group-path、archive occurrence identity |
| object shape | object-key、shape-version、canonical declaration rows、shape-digest |
| read | event-key、read-kind、stable-key、observed value |
| decision | event-key、parent-event、trigger、read-row range、ordered writes |
| state write | kind、stable target key、recorded canonical value |
| admitted order | 有序 object-key 数组 |
| group owner | signature、winning object-key／group index |
| final binding | name、definition-kind、owner-key／original symbol index，或 common／synthetic 配方 |
| reference origin | object-key、原 section index、原 relocation ordinal 或显式根键、reason key |
| diagnostic event | code、severity、稳定 origin key、结构化 message arguments |

复用 support 的 JCS codec，不再为 cache 引入另一套宿主二进制结构序列化。当前证书 codec 的 payload 上限为 64 MiB、节点上限为 4,000,000，和普通请求的节点预算分开；读写使用相同限制，超限继续完整解析并报告辅助状态。计数／索引均为 JSON 安全整数；可能超出该范围的 ELF u64 属性在 schema 中使用规范小写十六进制字符串，禁止先转 double。字符串以 UTF-8 编码，表引用按已解析 schema 检查范围、计数和资源上限。JCS 的字节开销纳入缓存成本，不预设压缩格式。

final bindings 保存定义来源／COMMON 决定／合成配方身份，不保存 VA、GOT 槽地址、当前 SymbolId 或旧 st_value。源定位通过当前对象及原 relocation ordinal 重建，避免函数体变化后沿用旧错误位置。成功路径中的 warning 也通过 diagnostic-events 按当前 origin 重新格式化，不能因缓存命中而丢掉诊断；影响诊断政策的选项纳入环境键。

LLD 的递归 lazy 抽取以 parent-event 记录嵌套关系，reads／writes 仍按实际生效时间线性排序。记录器不能把外层尚未完成的写操作移到内层事件之前。加载时检查事件引用与嵌套平衡。

### 3.5 命中与恢复路径

1. P1 完成输入快照核验后加载当前环境键对应证书；无证书直接完整解析。
2. 读取所有涉及当前控制路径的对象 shape 及索引；任一不匹配立即结束验证，不继续验证剩余表。
3. `CertificateValidator` 在私有 `ValidationState` 中按 event 顺序验证读取。当前状态读取由已验证前缀的 recorded writes 建立；archive／candidate 等外部读取从当前输入获取。
4. 一个决策的全部读取与声明约束匹配后，直接应用该决策的 recorded writes，不调用候选调度或择优算法。不能通过“再完整解析一次然后比较”实现所谓复用。
5. 全证书通过后，按 admitted order 给本次对象分配运行时 ID，并由 final bindings 重建真实符号表、组表和当前需求来源。验证期间的临时对象不泄漏到主会话。
6. 检查解析阶段不变量，构造 `ResolvedLink`，继续当前 P4–P10。未命中则丢弃私有验证状态，从同一输入快照执行完整解析。

shape 相同且每个读取都相同，固定策略才能推出相同状态转移。这个归纳依赖“所有影响选择的读取被捕获”；策略代码新增读取而 observer 未覆盖属于实现错误，不能通过证书哈希规避。

恢复符号表仍有线性成本，验证可能接近重算。该设计不预设性能优势；明确观测 hashing、shape extraction、validation、rebuild 与 full resolution 各自成本。

### 3.6 归档组、COMMON 与 COMDAT

完整功能始终支持这些输入。证书策略定义覆盖位图：`ordinary-archive`、`weak`、`common`、`comdat`、`archive-group`、`tls-normalization`。输入使用的语义不在当前可验证覆盖内时返回 `NotApplicable(reason)` 并完整解析；不能生成看似成功但缺读取条件的证书。

COMMON 需要记录覆盖资格与最大大小／对齐条件；COMDAT 需要记录组所有者读取和试算未提交状态；归档组需要记录输入 occurrence、轮次和成员首次激活。最终完整系统为这些模式提供观测与回退，不以启用缓存为前提改变选择规则。

### 3.7 缓存事务和并发

目录布局为 `<cache>/<environmentHash>/current.cert`，每次写入使用唯一临时文件、完整摘要和原子替换。相同环境的并发调用可最后写入者胜出；下一次仍验证当前输入，不需要依靠文件锁保证证书语义正确。

调用加载后持有自己的完整证书快照，不在验证中跟随别人替换的文件。成功可执行文件发布后再写缓存，失败或取消不发布新证书。缓存 I/O 错误记 warning／miss，显式 profile 读取错误则不同，是请求无法执行。

观测项包括覆盖位图、hit／miss／not-applicable、首个失效事件与原因、读取条件数、证书字节数和真正跳过的候选选择数。诊断辅助查询不混入证书读取集合。

## 4. N3 的 profile 与合法布局空间

### 4.1 输入格式与稳定映射

profile 本身为带外部 SHA-256 的 schema 1 JSON；大小和条目数有资源上限。逻辑字段如下：

```text
schema, target, page-size=4096
objects: [{key, digest, sections:[{elf-index,size,alignment}]}]
phases: [{id, weight, page-budget, accesses:[{object,section,offset,length,kind}]}]
optional-seeds: [{name, per-output-section-order}]
```

实现中的 `target` 为固定 triple 字符串；对象 `key` 使用 `o<occurrence>`，归档成员为 `o<occurrence>:m<member ordinal>`，`digest` 绑定该对象完整 ELF 字节。访问的 `object` 引用该 key。外部种子的 `per-output-section-order` 为 `{section: 输出节名, chunks:[{object,section:原 ELF 索引}]}` 数组；歧义输出节名拒绝。

所有数值为非负安全整数，phase weight 必须大于零，至少存在一个可用于当前 order domain 的有效访问；否则返回 profile 输入错误。访问区间必须在该对象当前节范围内，kind 只取 code／readonly。对象摘要、原节索引、大小与对齐匹配当前快照。显式开启 N3 时失配给出 `NOVA-L-PROFILE`，不默默使用旧热度。

采集端从参考 ELF 的 build identity 和链接 map 把 PC／只读地址还原为输入对象＋节内区间，profile 只保存后者。合成内容、无法归属地址和堆数据不猜测为某个静态对象。COMDAT 丢弃副本按当前选择过滤，不将其轨迹重复算入胜出者；覆盖比例写入报告。

### 4.2 允许重排的单元

`OrderDomain` 是同一个可重排输出节内的连续普通 chunk。固定 prefix／suffix、SHF_LINK_ORDER 关联、初始化代码／数组、EH、TLS、synthetic 和用户显式固定项形成 barrier。无 profile 单元保留相对顺序，但允许被整体移动的 profile 项绕过；此政策由 domain builder 显式生成，不由搜索器猜测。

一个输入节是最小移动单元，不拆分函数、不重写节内代码或数据。多个别名映射到同一 chunk 只产生一个移动项。N3 不把 RW／RELRO 数据当作 R，也不混合 R 和 RX。

### 4.3 精确成本评估

`TrialLayoutEngine` 消费完整 `FrozenImageRecipe` 和候选顺序，调用与正式布局相同的顺序规则，输出私有候选 `ImagePlanView`。计算包括所有段起点、输出节对齐、synthetic 大小、NOBITS 和文件增长，不能仅估算被交换的两个节。

访问区间 `[v,v+len)` 映射到实际 4 KiB 页集合。以 `(phase,permission-class,page)` 计数，多个访问落同页只计一次；code／readonly 的不相交 VA 页不会合并。零长度访问不计页。

目标用受检 128 位整数求值：阶段 weight、lambda、mu、预算均为整数。所有候选使用同一标度，不用浮点误差打破平局。文件增长以默认顺序的本次镜像 fileSize 为基准，正增长受 hard cap 限制。

候选还必须通过 `RangeConstraintSet`，包括 PC32／GOT／IPLT 距离、EH 表范围和已知地址限制。该约束集由 P5 重定位扫描产出；发现没有列入约束的新范围依赖是内部错误。候选不执行真实输出，也不执行 IFUNC resolver。

### 4.4 搜索规则

候选种子为稳定默认顺序、同样成本框架下的代码／数据独立优化、profile 提供的有效外部排序结果。无外部种子也能完整运行；不运行时调用 LLD 或链接 LLVM BP 库。

固定搜索预算按候选评估次数计。对每个 domain 按稳定 ID 枚举：相距不超过 64 个移动项的交换、移动到已有页边界附近位置、以及该范围内的 page-sized window 重排建议。建议只改变顺序，不强制插入额外页填充。

每轮比较全部本轮预算内合法建议，选择完整 J 最低且严格改善的动作；相同分数按 `(domain ID,operation kind,source ID,destination ID)` 决胜。按固定 domain 次序交替处理 R／RX，直到预算用完或一轮无改善。独立种子也使用同样候选预算口径，避免把多花搜索时间当作联合目标收益。

初次实现可以完整重算候选布局和页集合，保证语义明确；增量页计数只是同接口的内部优化，必须覆盖受影响后缀与后续输出节的地址变化。这个实现选择不缩小最终功能，也不预设 25k 行内必须做复杂启发式缓存。

P7 生成正式 ImagePlan 后用它重新求 J 和约束。若与试探布局不一致，返回内部错误；如果合法最终结果未优于默认，则使用默认顺序并在 report 明示无改善。N3 关闭不解析 profile、不维护页计数。

## 5. LLD 的三个适配边界

固定源码为研究设计记录的提交，最终实验基线是同提交、同构建选项的原实现。LLD 适配文件不属于 NVLD core，不把公共头塞进 LLVM 全局对象模型。

| 设计 | 适配 API | 允许写入与保留语义 |
| --- | --- | --- |
| N1 | `LldAlignRunAdapter` 把 `assignOffsets` 内合格连续输入节转换成 AlignItem | 只回写对应输入节 offset，并按原接口更新外围 dot／size；特殊命令继续原实现 |
| N2 | `LldResolutionObserver` 包装 `parseLazy/extract/resolve` 与组／符号读取；`LldDecisionReplayer` 重建当前对象状态 | 保存 lazy 登记语义及真实提交顺序，不能套 NVLD 的有序扫描政策 |
| N3 | `LldOrderExporter` 输出 symbol-ordering-file＋layout manifest，`LldLayoutReader` 回读实际布局 | 原版 LLD 可运行；主实验关闭与该输入排序冲突的其他排序选项并记录配置 |

N1 adapter 的固定覆盖条件为：本目标静态 AMD64、无 SECTIONS 脚本、普通分配 InputSection、无 TLS／LINK_ORDER／spill／特殊 synthetic、无本轮可变大小。以当前绝对 dot 作为 run 起点，结果转成 `outSecOff=VA-sec.addr`。成功后统一写回 offsets、dot 和 `expandOutputSection(endDot-startDot)`；没有中间脚本 SIZEOF 读取时才允许批量更新。RELRO padding 和外围状态继续原实现。任何大小／松弛迭代都重新构造 run，不复用上轮摘要。

N2 必须记录不只归档索引查询，还包含 lazy 定义登记、binding、COMDAT 决定和触发抽取的状态。在最保守覆盖模式中验证完整 lazy 输入结构；开放细粒度失效时补齐对应 read set。未覆盖模式继续原解析，不改变 LLD 接受反向归档依赖的能力。

N3 的外部排序器使用同一核心候选搜索，但通过 LLD manifest 确定 domain 与当前布局。每个候选可由独立 LLD 试链接取得精确布局，保证该路径无须重建通用脚本解释器；其额外链接开销必须计入 N3 在 LLD 中的成本。NVLD 使用纯内部 TrialLayoutEngine，两个适配器的代价分别报告。

symbol-ordering-file 无法表达的 barrier／局部符号歧义／脚本排序不能假装保留：适配器只接纳能通过其配置和最终布局检查的输入；需要全域优化时才实现 LLD 内部 order pass。外部接入与内部接入不算两项创新。

## 6. 三项同时开启时的执行关系

N2 完成当前 ResolvedLink → 当前 Nova ABI 检查 → 当前资源／synthetic 固定 → N3 选择当前节顺序 → N1 为该顺序求正式地址 → 当前重定位／写出。任何优化都不接受上一轮 VA 作为当前真值。

N3 candidate 可用顺序布局评估，正式布局可用 N1；两者必须产生同一布局规则结果。N2 缓存不保存 N3 的顺序或 profile 分数，避免 profile 变化误复用旧顺序。N1 的 scratch 不进入 N2 证书。

观测输出采用 schema 1 trace JSON，至少有阶段耗时、输入／抽取数量、N1 覆盖、N2 失效原因、N3 候选数／基线与最终 J、资源计数和峰值内存。它是辅助文件，不占 stdout；stdout 仍只使用工程契约原有基础字段，辅助失败通过 diagnostics warning 表达。


当前 LLD N2 另有保守外部接入：绑定全部 lazy 控制形状，使用 LLD 原生 trace 的实际激活顺序；miss 时先证明闭包链接与原生产物字节相同，hit 时交给 LLD 当前选中对象，省去原归档候选选择。此模式保留当前完整布局／重定位，控制形状解码与 miss 额外链接计入成本。具体覆盖见 [LLD N2 工具](../../adapters/lld/n2/README.md)。它不替代上文内部 observer 的细粒度实现要求；两者状态分别报告。
