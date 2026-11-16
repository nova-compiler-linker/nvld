# 输入、符号解析与 Nova ABI

本文细化 [总体架构](README.md) 的 P0–P4。完整 ELF 交付范围保持不变；所有定义选择只在这里发生。

## 1. 请求与 SDK 规范化

`RequestReader` 解析工程契约 schema 1，拒绝重复键、非法 UTF-8、超限嵌套、未知基础字段和未知必需能力。JSON 保留精确整数，拒绝 NaN／Infinity；协议不使用浮点地址。路径基于绝对 `base-dir`，SDK 相对路径基于描述符目录；标准化后打开文件，检查实际文件身份，不能只凭路径文本排除别名。

`SdkRecipe` 是读入且核验摘要后的不可变值：目标、工具链身份、部署基线、CRT 顺序、归档图、Runtime／uni 提供记录、合成边界符号配方。运行时不调用编译器探测路径，不解释系统 `.so` 链接脚本，不搜索宿主库目录。

输入图展开为：

```text
Sequence(crt-before, request-objects, sdk-libraries, crt-after)
sdk-libraries := Object | ArchiveOccurrence | Group(ArchiveOccurrence...)
```

组只含普通归档，不嵌套。显式对象按当前位置激活，归档按当前位置求闭包，组按子项顺序重复处理直到无新成员。一个物理归档允许多次出现以表达有序语义；用户显式对象重复、同一对象的路径别名、SDK CRT 与显式对象重复均拒绝。相同字节但物理身份不同的对象不自动合并。

`EffectiveOptions` 包括目标、ABI、Runtime、入口政策、SDK 语义配置、输出策略、全部优化选项、资源上限和报告路径。链接配置只来自已规范化请求和显式 CLI；不读取隐藏的 `LIBRARY_PATH` 或宿主默认 SDK。

版本处理：请求与对象的 Runtime 最低版本必须由 SDK 满足；SemVer 比较按主／次／修订和 prerelease 规则实现。SDK 要求的最低 Linux 内核不得高于请求部署基线。静态产物没有目标机器 glibc 的动态依赖，`minimum-libc` 约束所选 SDK 的 libc 契约，不假装在运行时查找 libc。

## 2. 不可变输入快照

`InputStore` 按物理文件身份去重存储，`InputGraph` 保留每次出现位置。打开普通文件后读取到拥有型字节缓冲，计算并核验 SHA-256；解析、摘要与最终复制都消费这份字节。禁止直接对可被外部修改的 mmap 输入反复取值。读取中变动导致摘要不匹配则拒绝；快照已经匹配后，外部路径再变化不影响本次链接。

所有相加、乘法、对齐和范围检查使用 `CheckedArithmetic`。ELF／归档的磁盘结构逐字段读取小端值，不将未对齐输入指针强转宿主结构。`ByteReader` 提供 `readU16/32/64`、有符号读取、ULEB/SLEB 和受检切片。

资源上限按请求、单文件、总快照、对象数、节数、符号数、重定位数、ABI 负载和证书事件计账。运行时 ID 最大 `UINT32_MAX-1`；超过可表示范围返回资源错误。可配置的内存预算耗尽时停止派发任务，不把分配失败伪装成对象格式错误。

## 3. ELF 与归档读取

### 3.1 ELF64 reader

接受 `ELFCLASS64 / ELFDATA2LSB / EM_X86_64 / ET_REL`，OSABI 为 System V 或 GNU，目标不允许未知必需机器标志。支持扩展节计数、`SHN_XINDEX` 和 `SHT_SYMTAB_SHNDX`，原始 ELF 索引保持原值。

检查节头表、节名表、符号表、字符串终止符、`sh_link/sh_info`、RELA 项大小、组成员索引、符号局部／全局分界和关联节类型。`sh_addralign=0` 规范为 1，其他对齐须为二的幂。`SHT_NOBITS` 只检验大小与地址算术，不把其 `sh_offset+size` 当作文件内容范围。

目标对象的活动重定位采用 `SHT_RELA`；`SHT_REL`、CREL、bitcode 和 ELF 可执行／共享输入明确拒绝。未入选归档成员的 ELF 内容不必全量解码；归档容器结构仍完整检查。

```cpp
struct PreparedObject {
  ObjectKey key;
  ByteRange image;
  std::vector<SectionDecl> sections;   // 原 ELF 索引可直接寻址
  std::vector<SymbolDecl> symbols;     // 含局部和全局
  std::vector<GroupDecl> groups;
  std::vector<RelocationDecl> relocs;  // 记录源节和原始 ordinal
  std::vector<EhRecordDecl> eh;
  std::vector<TransformCandidate> tls;
  Optional<NovaRecordView> nova;
};
```

准备不驻留全局符号名、不分配 ObjectId、不决定 COMDAT 去留。相同候选的准备结果可以在单次链接复用。

### 3.2 归档 reader

支持 GNU/SysV `ar` 的魔数、60 字节成员头、偶数字节填充、`/` 和 `/SYM64/` 索引、`//` 长名称表与 `/offset` 名称。索引中的整数按归档格式读取，不默认小端。BSD extended-name、thin archive、嵌套归档和缺少所需索引的库拒绝，诊断要求用匹配的 `ar` 重建。

`ArchiveIndex` 保存物理成员顺序和 `name → ordered member candidates`。验证索引偏移实际指向合法成员头，不允许伪偏移落到成员内容。重复索引条目保留其定义的候选关系，调度按成员序号去重。

`PhysicalMemberKey=(SnapshotId,member header offset)` 仅用于本次链接防止同一物理成员因归档重复出现而激活两次。持久键不用旧 header offset，N2 根据当前成员表重映射。两个不同归档中的相同对象不是同一物理成员。

## 4. 对象激活与节存活

激活是唯一的语义提交动作，次序为：

1. 解析器先以当前组表试算整个对象的组去留，检查所有组声明完整。
2. 生成 `ActivationDelta`：组声明、保留定义、保留重定位需求、特殊节依赖和当前来源键。
3. 如果对象是归档候选，确认至少一个触发需求会被本对象的有效定义满足；否则不提交组声明，不影响后续胜出者。
4. 分配 ObjectId／InputSectionId，提交组去留、全部保留定义，再提交需求，避免对象内部先引用后定义造成错误抽取。
5. 记录对象进入原因及所有状态变化，再激活相关归档候选。

COMDAT 按签名选最早进入的整组，组内普通节和相关重定位一起保留或丢弃。非 COMDAT `SHT_GROUP` 成员一起保留。引用方不允许因探测候选而提前占有组签名。

节状态为 `Undecided → Kept | DiscardedGroup | Excluded | MetadataOnly`，一经正式激活不逆转。默认保留所有已纳入对象的分配节；不做 section GC／ICF。`SHF_EXCLUDE` 内容不进入输出，若活动引用仍要求其本地定义则诊断，不默默补零。

`.eh_frame` 在准备时拆为记录，激活时按代码组去留保留 FDE，并仅登记被保留记录与其 CIE 的真实需求。需要 TLS 等长规范化的指令组合也在激活前识别，其依赖集合与模板身份进入解析摘要；后续被消耗的 `__tls_get_addr` 调用重定位不再触发归档抽取。具体改写与补丁留到资源阶段。

## 5. 符号模型

```cpp
enum class DefinitionKind { None, Weak, Common, Strong, Synthetic };
struct SymbolState {
  NameId name;
  DefinitionKind kind;
  DefinitionRef definition;           // 当前对象与原始符号索引
  CommonInfo common;                 // max size / max align / TLS 类别
  ReferenceSummary references;       // 强／弱需求和最早原因
  SymbolAttributes attributes;       // 类型、可见性等
  uint64_t generation;               // 真正状态变化才增加
};
```

一个全局名字只有一个 `SymbolState`；所有选择通过 `ResolutionEngine::applyDefinition`。局部符号通过 `(ObjectId,elf symbol index)` 直接访问，不参与全局 hash。`STT_SECTION`、`STT_FILE`、绝对定义和普通定义分别表示，不从“值为零”推断未定义。

`STB_GNU_UNIQUE` 在本静态目标中按弱类定义选择并保留原属性证据，优先最早副本，普通强定义可覆盖；这与 Nova 导出必须强定义的政策分开。TLS 与非 TLS 符号类型冲突拒绝；`STT_NOTYPE` 允许在兼容使用中由实际定义补全类型。

### 5.1 定义转移表

表格排除已丢弃组中的声明；绝对强定义同样参加冲突检查，不设置 GNU ld 的任意允许多定义开关。

| 当前／新定义 | 弱类定义 | COMMON | 普通强定义 |
| --- | --- | --- | --- |
| 空／仅引用 | 接受 | 接受 | 接受 |
| 弱类 | 保留最早 | 替换为 COMMON | 替换为强定义 |
| COMMON | 保留 COMMON | 大小与对齐分别取最大 | 替换为强定义 |
| 强定义 | 保留强定义 | 保留强定义 | 重复定义错误 |
| SDK 预留合成定义 | 冲突 | 冲突 | 冲突 |

COMMON 的来源列表保留用于诊断，最终在资源阶段变为合成 `.bss.common` 项；TLS COMMON 若出现，则与同类符号合并并放入 `.tbss.common`，不能混入普通 BSS。其 `st_value` 是对齐而非地址。

可见性按最严格有效声明合并；本项目不存在动态抢占，因此 default／hidden／protected 不改变静态选址，但会改变输出属性和可见性检查。未定义弱引用最终值为零，不触发归档。一个名字一旦有强需求，后续弱需求不能将其降回弱需求。

### 5.2 需求来源与闭包

强／弱需求来自保留分配内容的有效重定位、保留 EH 记录、入口和显式 SDK 根。未实际引用的 undefined symtab 项不因存在于表中就抽取归档；这沿用工程契约的活跃重定位政策，可能与系统链接器在边缘输入中不同，必须在差分报告注明。

`Demand` 保存名字、强弱类别、当前来源键、操作分类和 `ReasonId`。消失于 LLVM 优化后的普通函数需求记录不单独拉入定义；Nova 类布局需求独立验证，不依赖是否存在 ELF 重定位。

`Reason` 形成有向因果图：显式输入／SDK 根 → 需求 → 候选查询 → 成员激活 → 新需求。每次最终绑定和被覆盖的弱定义都保留事件。`--explain` 查询这份图，格式化器不重新运行解析。

## 6. 有序归档算法

`ResolutionEngine` 按 `InputGraph` 顺序处理。当前归档维护成员序号最小堆、每成员触发需求集合、已激活成员集、符号 generation 订阅及本轮入队标记。

```text
visit archive:
  register unresolved strong demands and eligible COMMON replacement probes
  while heap not empty:
    member = pop earliest member
    recheck all triggers against current symbol generations
    if none still applicable: record skipped event; continue
    prepare member (cached within this session)
    preview group decisions and effective definitions
    if no trigger is genuinely satisfied: record eligibility failure; continue
    commit complete ActivationDelta
    query only symbols whose resolution demand changed
```

COMMON 覆盖探测只为合格的实际数据定义激活成员：普通数据 COMMON 匹配对象／未指定类型的非可执行分配数据定义；TLS COMMON 匹配 TLS 数据定义。仅函数、弱定义或最终丢弃组的定义不满足此探测。此规则属于 NVLD 固定策略版本，LLD 适配不复用该判定代码。

组中的归档按原次序扫描。后方成员产生的前方归档需求标记挂起，下一轮访问；整轮无新增物理成员即结束。每轮要么新增至少一个成员，要么结束，有限输入保证终止。仅查询／准备候选不算进展，不得导致空转。

离开普通归档后不因后续对象新增引用而回头搜索。最终未满足需求可根据已经保存的索引给出反向依赖建议，但诊断辅助查询不改变抽取结果，也不混入 N2 的决策读取集合。

`ResolutionObserver` 是只读事件出口，见证采集不自行择优。N2 回放只在全部验证条件成立后恢复同样的激活／定义决定，见研究集成规格。

## 7. 合成定义与解析结束

SDK 配方和固定目标规则在解析开始前声明 `SyntheticPromise`：初始化数组、`__ehdr_start`、`_GLOBAL_OFFSET_TABLE_`、IPLT 边界、镜像末尾等。每个名字明确所有权和边界含义，最终地址由镜像阶段绑定。

`__dso_handle` 等 CRT 自己提供的符号不合成；静态输出不生成 `_DYNAMIC`，未满足的弱 `_DYNAMIC` 保持零。SDK 需要的 `__start_* / __stop_*` 必须有已核验的节边界配方，不任意猜测一个输入符号就是边界。

合成配方种类固定为 `ElfHeader`、`InitArrayRange`、`GotBase`、`IpltRelocRange`、`BssStart`、`LastReadonlyEnd`、`InitializedDataEnd`、`ImageEnd` 与 `NamedSectionBoundary`。`_end/end` 绑定最后 LOAD 的内存末尾，`_edata/edata` 绑定最后装载文件数据末尾，`_etext/etext` 绑定最后非 W LOAD 的内容末尾，不能机械地绑定某个名叫 `.data` 的节。

SDK 原有 `{name,section,boundary}` 中，section 除真实输出节名外接受保留 selector `@elf-header`、`@got`、`@iplt-relocs`、`@bss`、`@last-readonly`、`@initialized-data`、`@image`；由它们规范化到上述种类。空数组／IPLT 范围两端相同；缺失普通 named section 时强边界需求报错，弱边界保留零。BSS 缺失时 `BssStart` 绑定 ImageEnd。GotBase 被引用但没有槽时保留零大小 GOT anchor，不能因为空节剔除而让预留符号悬空。

结束时检查：所有强需求有普通、COMMON 或合成提供者；重复强定义无冲突；对象／组状态固定；每个 admitted member 仅激活一次；所有引用到丢弃本地定义的情况有明确处置。

对于保留普通内容对已丢弃组局部符号的引用，返回带目标组来源的错误。指向全局符号时重新使用最终全局定义。EH 的已丢弃代码 FDE 被剪除；已剥离调试内容不参加活动引用。没有通用“丢弃地址写零”策略。

## 8. Nova 记录与 ABI 验证

### 8.1 生产者与信任边界

`.nova.abi` 帧和 JCS 负载延续工程契约。校验魔数、48 字节头、长度、负载摘要、UTF-8、schema、目标、ABI、Runtime、包身份、模块和能力。帧只有一条，节不分配、不执行，不复制到装载镜像。

JSON 规范化遵守 RFC 8785：键按 UTF-16 顺序，字符串采用规定转义，不做 Unicode 正规化。ABI 契约当前只使用字符串、布尔、null、数组、对象及安全整数；拒绝超出精确 JSON 安全整数范围的 ABI 数值，ELF64 字段仍按 64 位处理。实现不能用按 UTF-8 字节排序近似 JCS。

链接器校验记录的内部一致性与已承诺定义，不从机器码证明记录真实。正确记录由 `nvc` 和包装生成器负责。无记录的纯原生辅助对象须以 native 角色显式列出，且无保留的 Nova 物理符号定义／引用。

### 8.2 校验顺序

1. 绑定包发布身份与模块。一个语言包名只绑定一套来源／发布身份；一个受管模块对应一个显式对象。当前请求不开放含 Nova 模块的二进制归档。
2. 重算 entity ID 与 contract digest，校验 `provides/needs/uses` 引用及重复实体一致性。
3. 对函数／存储／Runtime 提供项校验本对象存在相应的强全局实体，类型、节类别和可见性相容；类布局提供项绑定到声明所属模块。
4. 对活动 ELF 调用／存储需求取最终符号的真实对象，在该对象中匹配实体与契约，不能挑另一份同名元数据绕过实际绑定。
5. 对无 ELF 重定位的字段访问、虚调用与分配需求，按实体所属包／模块找到实际类布局提供者，完整比较冻结布局。
6. 比较失败时先摘要判异，再给出首个结构化差异和最早 uses 源码证据。所有元数据来自当前快照，N2 命中不跳过这一阶段。

普通调用需求如果优化后已经没有机器码引用，可不强制引入提供者，但需求记录自身仍须合法且不互相冲突。类布局需求不得因此豁免。

### 8.3 入口

生产 CLI 的 Nova executable 必须有且仅有一个来自 application 角色、属于 root-package 的顶层 `main`，无参、返回 Nova int、允许 sync／async。其对象必须实际定义强全局 C 适配 `main`；SDK CRT 独占 `_start`。包对象中的 main、原生伪适配或同名入口冲突均拒绝。

async 的 `run_main` 适配由编译器生成，链接器只检查契约和真实 Runtime 提供者。core 测试可通过专用 `RawElfEntry` 测试选项链接无 Nova 的 `_start`；该开关不暴露给 schema 1 生产请求，不能绕过 CLI 的入口保证。

P4 输出 `ValidatedProgram`，后续阶段不得改变对象集合或定义来源。如果资源规划发现遗漏的 ABI／符号需求，必须回报实现缺陷，而不是绕过检查追加库。

GNU 对象中以已定义 STT_SECTION 作为签名的 COMDAT 允许其符号名为空（例如 GCC `.stapsdt.base`）；空串本身作为组键，按同样的 first-owner 规则处理，与固定 LLD 的读取一致。零符号、未定义符号或其他空签名仍拒绝；该输入支持政策对应解析策略 v4，shape v2 已包含真实签名字段。
