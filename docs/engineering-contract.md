# NVLD 工程接口与静态 ELF 契约

本文保存完整交付的工程契约，章节号沿用原设计，供 [研究设计](research.md) 引用。研究选题、优先级和实施顺序以研究设计为准；具体实现机制及本文的进一步细化以 [完整架构](architecture/README.md) 为准；§9 的测试顺序是完整实现过程中的检查点，不构成 MVP 交付。§10 为原工作区核查记录，未在本次全部重跑。

## 1. 验收交付

`nvld` 接受 Nova 与原生目标文件，以及固定的目标 SDK，生成可直接在 Linux x86-64 上执行的静态 ELF。现场从本地源码编译，由 `nvc --emit=exe` 调用 `nvld`，再运行 benchmark。Nova 和 C++ 包均可从源码发布，现场用显式构建步骤生成接口与对象文件。链接器协议也可供后续 `nvp` 仓库直接复用。

第一版的目标是 `x86_64-unknown-linux-gnu`，启动环境为 Linux SysV AMD64，输出为小端 ELF64 `ET_EXEC`。Nova Runtime、标准包、原生依赖、libc 和 C++ 运行库全部静态链接。产物须通过 ELF 检查，确认程序头没有 `PT_INTERP` 和 `PT_DYNAMIC`。共享库、PIE、LTO 和其他目标收到明确的输入错误。

语言规则来自 NVC 的合并版 §8.1、§11.5、§11.6，以及第 1 章 §1.5。包与 ABI 工作草案的 A-OBJ、A-LINK、P-PROTO 提供对象记录和机器接口的形状。课堂版与当前 `nvc` 的 `_NV…`／`_NVG…`、`nova-runtime-v1` 兼容。本设计把该 ABI 标为 `nvc-nova-2.0-elf-v1`，供这组工具共同声明。工作草案的 `nova-native-1` 使用 `_NV1_…` 和 `nova-rt-1`，收到该 ABI 时明确拒绝；升级时由生产者和消费者一起迁移。

## 2. 职责与目标范围

| 部件 | 负责的接口 |
| --- | --- |
| `nvc` | 类型检查、重载决议、符号修饰、类布局、模块对象记录和 Nova 入口适配；作为现阶段的验收驱动生成链接请求 |
| `nvld` | 读取 ELF 与归档，解析符号并抽取成员，校验 Nova ABI 和入口，合并与布局节、应用重定位、写出并发布静态 ELF |
| SDK | 提供匹配的 `uni`、Runtime、静态 GNU sysroot、C++ 工具链和目标程序启动文件 |

首版在 `nvld` 仓库内实现完整的静态链接路径。输入解析、符号与归档解析、节布局、重定位和 ELF 写出全部在 `nvld` 进程内完成。Clang／GCC 用于生成目标文件，系统链接器只出现在差分测试中。实现采用 C++17，与现有 Nova 工具链的宿主语言一致。

项目保留 Linux x86-64 GNU 目标。第一版的兼容边界是一套固定的静态 SDK 与课堂程序集合。SDK 带 GNU CRT、Nova Runtime 和 C++/C 静态库。Linux CRT 提供 `_start`、初始化 C++ 全局对象，再调用 `nvc` 发出的 C ABI `main`。无 libc 的启动对象用于先验证最小 ELF 链路。正式验收用真实 Runtime、`uni` 与 C++ `math`，按 §9 验证。

## 3. 命令与请求

```text
nvld --capabilities
nvld --request link.json
```

面向用户的入口由 `nvc` 提供。

```text
nvc --emit=exe --target x86_64-unknown-linux-gnu --sdk sdk/nova-sdk.json --link-inputs math.build.json -o build/bench app.nova helper.nova
```

这是 nvc 驱动与包管理器的交接接口。当前 nvp 通过显式 `--nvc`／`--backend`／`--nvld` 工具和 build/link 参数生成对象、ABI declarations 与最终请求；下面的 `--link-inputs` JSON 是早期草案，保留用于说明输入角色，不是当前 CLI 的唯一入口。`--link-inputs` 可省略；指定时读一个 schema 1 JSON 对象，包含 `bindings` 和 `inputs` 两个数组。前者是编译所需的包／模块接口绑定，后者是按序给出的 `{path,kind,digest,role}` 目标输入。路径相对清单目录，`nvc` 转换成实际请求的绝对路径。C++ 包可先用仓库内脚本或 CMake 生成包装对象与清单。`nvc` 每次对一组应用模块执行语义分析，分别选择 primary 模块生成各自的对象，并把应用对象、显式依赖和 SDK 写入请求。

`nvld` 在独立仓库构建和验收。`nvc` 发行版配对发布兼容的 `nvld`，默认通过工具链安装目录定位，构建与测试可配置绝对路径。驱动在请求前核对所需协议与 ABI 能力。LLVM IR 路径服务编译阶段，`--emit=obj` 交付带记录的对象，`--emit=exe` 继续发起链接。跨仓库集成只依赖可执行程序和机器协议。

`--capabilities` 返回 schema、tool、version、operations、targets、abi、runtime、extensions。当前操作为 `link`，能力列表声明本节的目标与 ABI。机器请求采用 NOVA-PKG 的 schema 1 信封。完整示例中的摘要为占位值，实际由构建端计算。

```json
{
  "schema": 1,
  "request-id": "bench-app",
  "operation": "link",
  "requires": ["nvc-2.0-static-link"],
  "base-dir": "/work/bench",
  "target": {
    "profile": "x86_64-linux-gnu",
    "os": "linux",
    "arch": "x86_64",
    "environment": "gnu",
    "cpu-features": [],
    "minimum-os": "4.19",
    "minimum-libc": "2.36",
    "abi": "nvc-nova-2.0-elf-v1",
    "runtime": {"family":"nova-runtime-v1","minimum-version":"1.0.0"}
  },
  "product-kind": "executable",
  "abi": "nvc-nova-2.0-elf-v1",
  "runtime": {"family":"nova-runtime-v1","minimum-version":"1.0.0"},
  "inputs": [
    {"path":"obj/app.o","kind":"object","digest":"sha256:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"},
    {"path":"obj/math.o","kind":"object","digest":"sha256:bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"}
  ],
  "exports": [],
  "outputs": {"primary":"out/bench"},
  "extensions": {
    "nvc-2.0-static-link": {
      "sdk": {"path":"sdk/nova-sdk.json","digest":"sha256:cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"},
      "root-package": "bench",
      "roles": ["application", "package"]
    }
  }
}
```

`roles` 和 `inputs` 逐项对应。所有应用对象归属于 `root-package`，每个应用或包对象定义一个 Nova 模块。第三种角色 `native` 为显式绑定的原生 ELF 对象，用于 C++ 包装层及其原生辅助代码。课堂版 `inputs` 接受 `object`，SDK 通过其描述符提供固定的静态归档。对含 Nova 成员的二进制归档，后续须实现实际成员抽取和验证闭环后再开放。

`base-dir` 使用绝对路径。请求中的文件路径相对该目录解析，SDK 内的相对路径相对 SDK 描述符。未知必需能力、重复 JSON 键、未知基础字段、重复显式对象输入、输出与任一输入或 SDK 文件别名冲突均拒绝；SDK 中归档的有序重复出现按架构规格保留。请求中的最低系统和 libc 版本须满足所选 SDK 的部署基线，示例值由课堂镜像确定后替换。SDK 描述符固定以下字段。

| 字段 | 内容 |
| --- | --- |
| `schema`、`target`、`triple` | 格式版本 1、完整目标描述符和对应 LLVM triple |
| `runtime-version` | 已安装 Runtime 的 SemVer 发布版本，满足请求与每个对象的最低版本 |
| `crt-before`、`crt-after` | 有序 CRT 对象数组，逐项为 `{path,digest}`。GNU SDK 的前段包含 `crt1.o`、`crti.o`、`crtbeginT.o`，后段包含 `crtend.o`、`crtn.o` |
| `libraries` | 有序归档项；每项为 `{path,digest}` 或 `{group:[{path,digest},...]}`。SDK 在这里声明 Runtime、标准包、libstdc++、libm、libc、编译器运行支持及依赖顺序 |
| `provides` | `uni` 与 Runtime 提供的实体项，用 `archive` 指向归档的 SDK 相对路径，用 `intrinsic` 标识编译期提供的入口 |
| `linker-symbols` | 固定 SDK 所需的额外符号及其边界配方，项为 `{name,section,boundary}`，`boundary` 取 `start` 或 `end`；section 可为真实输出节名或架构规格定义的 `@image` 等保留 selector |

完整输入顺序是 `crt-before → inputs → libraries → crt-after`。构建 SDK 时可由工具链查询 CRT 与静态库，再把解析后的对象、库顺序、摘要写入描述符。链接运行时直接消费这些路径。项目用同一 SDK 生成 C++ 包对象，输出 ELF 的机器、字节序、ABI 和部署基线在入口处校验。严格复现配置固定完整 SDK 镜像。

stdout 只输出一个 JSON 对象，字段为 `schema`、`request-id`、`status`、`diagnostics`、`outputs`。成功状态 `ok`，输出项为 `path`、`kind`（`executable`）、`size` 和 `digest`。失败状态 `error`，`outputs` 为空。无法读出请求 ID 时使用 `null`。辅助日志写 stderr。

## 4. 编译交接与对象记录

`nvc` 使用每个模块的真实包名、模块名和声明身份，分别生成一个 `.o`。调用者可以提供依赖模块的源接口，在 ABI 接口工具就绪后可改用 `.nvi`。编译对象时选择一个 primary 模块，引用模块参与语义分析，只在它们各自的对象中定义符号。Nova 编写的包直接走这个路径。C++ 包使用语言规范的 `.novai` 表达 Nova 可见声明，构建器把包装层编成目标 ELF，使用稳定的 `extern "C"` 链接名和同源 ABI 契约。

`nvc` 中端在优化完成后导出结构化契约，后端交付适配层写入 ELF `.nova.abi`，节为非分配、非可执行的 `SHT_PROGBITS`，对齐 1。记录复用 A-OBJ-1 帧，共 48 字节头部。前 8 字节为 `NOVAABI1`，后接小端 `u64` 负载长度、32 字节 SHA-256 摘要和 UTF-8 JCS JSON 负载。课堂版每个受管对象有一条记录。对象内容摘要由链接请求绑定，帧摘要用于检查记录。直接从当前 IR JSON 改扩展名得到的文件不满足这个契约。

记录基础字段采用 A-OBJ 附录的 `schema`、`requires`、`abi`、`target`、`runtime`、`package`、`series`、`variant`、`interface-digests`、`provides`、`needs`、`initialization`、`extensions`。课堂版固定 `schema=1`、`series="v1"`、`variant="default"`、`initialization=[]`。包记录包含 `origin`、`namespace`、`name`、`version`。同一个语言包名只绑定一套对象来源和发布身份，以适配当前按包名修饰的实现。若有 `.nvi`，构建器在消费接口时验证文件摘要，链接器按每个实际使用实体验证兼容性。

| 契约 | 提供方与需求方参与匹配的字段 |
| --- | --- |
| 函数和 Runtime 入口 | `symbol`、`cc`、`execution`、`receiver`、`params`、`result`、`physical`。`receiver` 是隐含接收者类型或 `null`，`physical` 记录按调用顺序的参数、返回值和各自 ABI 属性 |
| 存储 | `symbol`、`type`、`size`、`alignment`、`writable` |
| 类布局 | `base`（基类 ID 或 `null`）、`size`、`alignment`、`vptr-offset`、`vtable-header-bytes`、`fields`（`owner`、`name`、`type`、`offset`）、`slots`（`index`、`symbol`、`contract-digest`） |

每个实体项含 `id`、`identity`、`contract` 和 `contract-digest`。课堂版 `identity` 固定含 `kind`（`function`、`storage`、`class-layout` 或 `runtime`）、`package`（语言包名）、`module`、`owner`（类名或 `null`）、`name`。函数另含 `execution` 与 `params`。参数和结果描述为 `{mode,type}`，引用描述记录目标可写性和槽位可变性。类型别名展开，名义类型引用其限定身份，数组保留元素与维度。任务和流的物理表示由 Runtime ABI 固定。`id` 与 `contract-digest` 分别使用对应 JSON 对象的 JCS SHA-256 摘要，显示格式是 `sha256:<hex>`。实体的物理符号沿用合并版 §11.6。类字段按偏移和声明身份排序，虚表按槽号排序。源码定位可以放在扩展中。

扩展 `nvc-2.0-static-link` 包含 `semantic-baseline`（`nova-2.0-2026-10-15`）、`triple`、`data-layout`（`nvc/lowering/Lowering.h` 中的完整 `backendDataLayout`）、`module` 和 `entry`。模块中没有定义顶层 `main` 时，`entry=null`。有定义时，`entry` 是一个对象，字段为 `id`、`symbol`、`execution`、`params`、`result`、`c-adapter`，其中 `c-adapter` 为 `"main"` 或 `null`。入口可以局部可见，同样填写这组字段。签名校验使用 Nova 的语义返回类型和 async 属性。

模块应记录所有影响代码生成的外部布局依赖，包括没有实际 ELF 引用的内联字段访问和虚调用。被使用的外部函数、存储及 Runtime 操作应保留需求记录。LLVM 优化消除了对应的机器码引用时，`nvld` 不要求为该符号引入定义。调用方缺少记录、需求描述冲突和已承诺的导出在对象中缺失均拒绝。每个 native 包装对象应带对应契约记录；纯原生辅助对象可以省略记录，但须以 `native` 角色显式列入，且无保留的 Nova 引用和定义。第一批 C++ 包装层覆盖 `math` 所需的 SysV C 标量函数。聚合、类、跨边界借用和异常互操作各自在生产者完整支持后声明能力。

## 5. 自研 ELF 链接流程

链接核心以一次 `LinkRequest` 为单位运行。CMake 提供一个 `nvld_core` 库，由 CLI 和测试共用。CLI 负责 JSON、退出码与输出文件的原子发布。核心处理固定的输入字节，生成确定的 `ImagePlan`、补丁与解析记录，由 ELF 写出器写入调用方提供的流。每个阶段独占自己产出的表，后续阶段使用只读引用。符号状态和选择规则集中在解析阶段，地址由布局阶段赋值。

| 阶段 | 主要输入 → 输出 | 阶段结束时的约束 |
| --- | --- | --- |
| 读取 | 输入字节 → `ObjectFile`、`ArchiveIndex` | 每个范围、索引与对象类型已校验；节内容仍引用原始输入字节 |
| 解析与 ABI 校验 | 对象及索引 → `ResolvedLink` | 对象成员、保留节、最终符号与选择原因固定；Nova 契约绑定到实际提供者 |
| 重定位扫描与布局 | `ResolvedLink` → `ImagePlan` | 合成节和槽位已预留；输入偏移到输出位置的映射、所有地址与程序头固定 |
| 重定位计算 | `ImagePlan` → 补丁序列 | 每条补丁的地址、宽度和计算结果均有效；补丁区间互不重叠 |
| 写出 | `ImagePlan` 与补丁 → ELF 文件 | 只按计划复制内容与写补丁，独立复读 ELF 后才发布 |

对象、输入节、全局符号使用稳定整数 ID。对象内的 ELF 索引保留原值，引用键为 `(ObjectId, input_index)`。全局名称在单次链接中驻留一次，使用 `SymbolId` 做哈希查找与槽位索引。局部符号通过原始对象和索引读取，绝对符号直接保存值。节映射保存 `(InputSectionId, offset) → (OutputSectionId, offset)`。普通节只需一个常量偏移，重写后的 `.eh_frame` 用记录区间映射。结构以顺序表持有，哈希表负责查找。对象解析可并行，提交顺序由请求位置及归档选择决定。诊断、归档成员次序和输出字节均以稳定顺序产生。

源码按读取、解析、Nova ABI、布局、AMD64 重定位和 ELF 写出组织。Nova ABI 验证器只读取已解析的符号与对象记录。AMD64 子模块独占重定位规则、TLS 计算和合成跳转桩，布局器接收它请求的大小、对齐与权限。布局层和写出层复用同一份节／段计划。测试通过阶段输出定位错误，例如单独断言某条重定位落到预期符号的 GOT 槽，或某个 `.bss` 地址只计入 `p_memsz`。

### 5.1 读取对象与归档

校验请求和全部文件摘要，用同一份已核验字节解析和生成。输入对象是 ELF64 小端 `EM_X86_64/ET_REL`。检查文件范围、节表、字符串终止符、符号绑定与索引、RELA 项宽度及写入范围。SDK 归档使用普通 GNU/SysV `ar`，解析成员表、长文件名、符号索引，验证索引指向成员头。只解析被抽取成员的 ELF 内容。无法识别的格式、活动节或重定位类型给出具体对象、节及类型。薄归档、链接脚本、共享库和 LTO 输入超出首版范围。

### 5.2 选择定义与校验 Nova ABI

**符号状态。** 每个全局名保存当前最优定义（空、弱定义、COMMON、强定义或预留的合成定义）、遇到的强引用与弱引用，以及定义者的对象和节。按强定义、COMMON、弱定义顺序择优。两个保留的普通强定义产生冲突。COMMON 取大小与对齐的各自最大值，最终放进 `.bss`。同名原生弱定义按对象进入顺序选择。未定义弱引用解析为零，不激活归档成员。符号需求来自保留分配节的有效重定位及入口等显式根。首版保留所有已纳入对象的分配节，按 COMDAT 等规定去重。GNU COMDAT 以组签名选择最早进入的组。同一对象先确定整组去留，再提交定义和引用。丢弃组里的引用不会触发归档抽取，相关展开记录也随之调整。Nova 受管导出使用强定义，入口适配符与 SDK 预留符号按各自规则检查。

**归档抽取。** 输入按从左到右处理，普通归档在其当前位置求闭包，组内归档可因循环依赖重复参与。每个归档索引从符号映射到成员，成员以归档身份和成员头偏移标识。抽取前重新检查成员的触发符号，处理候选入队后已被其他成员满足的情况。

1. 为当前归档建立候选最小堆，键为成员在归档中的顺序。打开归档时，用索引登记当前未满足的强引用。为 GNU 的 COMMON 覆盖规则登记单独的需求，候选只读取必要符号头，确认存在合格的实际数据定义后再激活该成员。
2. 取出最小候选。先重查需求，再从对象的符号表和 COMDAT 状态确认该候选将提供有效的定义。确认后一次性提交保留定义和引用，并记录触发引用。索引条目只给出候选，已经丢弃的组不能用来满足它。新出现的未满足符号只查相关索引条目。一个成员可挂多个触发符号，同一归档求闭包时合并到同一个候选。仅用于探测的对象按成员身份缓存读取得到的元数据。
3. 归档组维护各归档的待处理集合，按组内顺序扫描。处理后方归档中新产生的前方需求保留到下一轮。组内一轮无新增成员时结束。离开普通归档后，若后续输入引入新的反向依赖，诊断给出该归档与引用者，显式组或正确的输入顺序可以解决此问题。

进入链接的成员集合只增不减。每轮组扫描要么提交至少一个此前未提交成员，要么结束。COMDAT 选择一经提交保持稳定。每个真正发生变化的符号状态才重新激活相关候选，有限输入下归档闭包必然终止。常用路径扫描活动对象里的符号和重定位一次。设 `I` 为访问的归档索引条目数，`Q` 为堆操作数，归档候选的调度成本为 `O(I + Q log Q)`，另计对象读取和组调度。组调度用挂起标记跳过空归档。输出包含成员的抽取原因、弱引用的处理和最终符号绑定。普通归档遇到同名候选时按本协议的成员顺序取舍，GNU ld 与 LLD 参考结果用于验收，按输入顺序政策允许的差异单独注明。

**闭包校验。** 所有成员确定后，从应用对象记录统计已定义的 Nova `main`，局部可见的入口也计入。要求恰有一个顶层、无参、返回 `int` 的 sync／async 入口，且其对象定义强全局 C 适配 `main`。CRT 独占 `_start`。`nvc` 为 async 入口生成 Runtime `run_main` 调用。Runtime、`uni` 随 SDK 加入，`print`、`println`、`input` 的符号引用按上述规则触发真实成员抽取，`math` 通过显式输入链接。

对保留重定位，每个 Nova 调用／存储需求查同一个最终 ELF 提供者，再从该对象找实体契约。类布局需求查真实所属包／模块的定义对象，单独按实体 ID 比较，字段访问或虚调用即使没有 ELF 重定位也参加校验。先比较规范化契约摘要，失配时对结构化字段做差，关联到最早的源码证据。SDK 保留符号必须来自匹配的真实提供者。每个未满足的强引用报告引用对象和位置。合成符号在解析时预留定义，布局时绑定地址。

### 5.3 合并节、规划地址

- 对所有保留的分配节生成布局计划。保持 CRT `.init`／`.fini` 片段顺序，按数值优先级排列 `.init_array.*`／`.fini_array.*`，同优先级保留输入顺序。保留 `SHF_MERGE` 输入的字节与相对位置，首版可跳过常量合并优化。对每个输入节记录输出偏移并尊重原始对齐。
- 在定址前扫描活动重定位，分配所需的 GOT、IFUNC 跳转桩、`.rela.iplt`，并确定展开表大小。处理 `.eh_frame` 的 CIE/FDE，移除已丢弃代码对应的 FDE，重新计算其 CIE 引用，最后置一个终止记录。保留有效的异常表，生成按 PC 有序的 `.eh_frame_hdr` 与相应程序头，供 SDK 的展开器使用。
- 镜像虚址从 `0x400000` 开始，按 R、RX、RW 划分 `PT_LOAD`，记录页对齐的文件偏移、内存大小和权限。ELF 与程序头位于首个可读段。RW 段先放文件数据、再放零填充尾部，`.bss` 通过 `p_memsz > p_filesz` 表达。TLS 模板以最大 TLS 对齐开始，由 `.tdata` 和紧随其后的 `.tbss` 生成 `PT_TLS`，前者计入文件大小，后者只增加内存大小。保证 `p_offset ≡ p_vaddr (mod p_align)`、段权限相容和非可执行栈。
- 解析 SDK 的合成符号，包括初始化数组边界、`__ehdr_start`、所需节的 `__start_*`／`__stop_*` 和静态 IFUNC 表边界。范围为空时两端取同一地址。超出 small code model 可达范围时诊断到对应的重定位。

每个输出节先按稳定次序累计 `offset = align_up(cursor, alignment)` 并检查加法溢出，再将同权限的连续输出节打包进一段。维护文件游标和虚址游标，已映射部分须满足段内偏移一致。分配节后缀为零填充时，继续推进内存游标；节头、字符串与其余文件元数据在装载范围外写出。GOT 槽按 `(SymbolId, slot_kind)` 去重，槽序使用活动重定位中首次出现次序。展开表的条目数由保留 FDE 决定，定址后只求表项 PC 并排序。所有合成内容的字节数、对齐和所属段都在求地址前确定，因此首版只需一次地址分配。

### 5.4 应用重定位

`S` 为最终符号地址，`A` 为 RELA 加数，`P` 为补丁位置虚址，`G` 为该符号的 GOT 槽位地址。节符号由输出节与输入偏移映射求地址。按 ABI 规定的位宽和有符号性写入小端字节，先检查溢出再写。

| 重定位 | 操作 |
| --- | --- |
| `R_X86_64_64`、`32`、`32S` | 写 `S+A`，`32` 检查无符号 32 位，`32S` 检查有符号 32 位 |
| `PC32`、`PLT32` | 写有符号 32 位 `S+A-P`；普通已定义函数可直接调用，IFUNC 使用其跳转桩地址 |
| `GOTPCREL`、`GOTPCRELX`、`REX_GOTPCRELX` | 保留原指令并写 `G+A-P`；普通槽初始化为目标地址，地址为零的弱引用保留零槽 |
| `TPOFF32`、`GOTTPOFF` | 对已对齐的 AMD64 TLS 模板，线程指针偏移为符号在模板内的偏移减去按 TLS 对齐向上取整的模板内存大小。`TPOFF32` 写偏移加 `A`，`GOTTPOFF` 写普通 GOT 寻址并在槽中记录 64 位线程指针偏移 |
| 静态 IFUNC | 为使用到的符号建立间接跳转桩和可写槽；符号地址引用统一指向桩。`.rela.iplt` 中每项 `R_X86_64_IRELATIVE` 的目标为槽地址，加数为 resolver 地址。glibc 的启动代码填槽 |

前六种对象重定位（`64`、`32`、`32S`、`PC32`、`PLT32`、`REX_GOTPCRELX`）已在 Nova 目标中测到。这是最低实现集。对固定 GNU SDK 的真实成员闭包生成额外重定位、节类型、合成符号清单，清单中的每项都须有实现和拒绝用例。SDK 身份和这份实测清单是发布门槛。

每种重定位对应一个 AMD64 规则，给出表达式、输入约束、写入宽度与允许值域。扫描阶段确认类别并预留槽；地址固定后，求值阶段产出 `{file_offset,width,value,source}`。输出区间须完全位于所属文件数据片段；加数和减法用带溢出检查的宽算术。补丁按文件偏移排序并验证无重叠后一次提交，计算过程中输入映射和输出缓冲均保持只读。`R_X86_64_NONE` 可作为空操作。首版保留 GOT 指令形式，也保持代码节大小，避免地址分配与指令变换构成循环。

### 5.5 写出与发布

`nvld` 直接写 ELF 文件头、程序头、输出节内容、节头、字符串表和静态符号表。`e_entry` 必须落入可执行的 `PT_LOAD`，输出含 `PT_GNU_STACK`，在使用 TLS／展开表时输出相应程序头。校验成品的 ELF 类型、文件范围、段对齐、权限及零填充逻辑，确认没有解释器与动态段，再计算摘要和设置执行位。使用同目录私有临时文件，成功后原子改名，失败保留旧输出。

验收记录保留 SDK 身份、输入成员与产物摘要。相同 SDK、输入与配置应产生同一份布局和输出字节，可独立构建复验。

## 6. NVLD 的设计亮点

### 校验固化在机器码中的 ABI 依赖

应用直接加载 `Point.x` 时，字段偏移是指令中的常量。虚调用的槽位也可能成为常量，调用方 ELF 中没有对应虚方法的未定义符号。两个对象的 `_NV` 符号表即使一致，混合不同版本仍可能读取错误的字段或调用错误的方法。

`nvc` 在生成这些操作时记录依赖。`nvld` 用 `need → provider` 找出它们对应的类布局。课堂版按冻结类的完整布局匹配，同时记录触发需求的操作类别与源码位置。后续若为可演进类型定义独立 ABI 能力，可以让读取、分配、派发各自拥有契约。冻结布局保持完整比较。

| 源码操作 | 链接器能报告的事实 |
| --- | --- |
| 读写跨模块实例字段 | 类身份、字段身份、类型和偏移变化 |
| 通过基类调用虚方法 | 接收者类、虚表槽号、槽上的实现符号和调用契约变化 |
| 分配或构造跨模块类 | 类大小、对齐、基类关系和布局变化 |
| 按符号调用外部函数 | 参数及返回契约变化，包括返回类型未进入修饰名的情况 |

用同一个调用方对象做三次演示。版本 A 成功链接运行。版本 B 保持公共符号集合，调整字段顺序或虚表槽位，`nvld` 定位到 ABI 差异并在布局前拒绝。版本 C 只新增一个未使用的模块级函数，调用方无需重编译即可成功链接。用 ELF 符号表、重定位和反汇编验证 B 的失配没有对应的 ELF 未定义符号。

对象记录在 `extensions.nvc-2.0-static-link.uses` 提供诊断证据。每项为 `{id, operation, member, location}`，`id` 指向 `needs`，`operation` 取 `field-access`、`virtual-call`、`allocation`、`direct-call` 或 `storage-access`，`member` 为字段身份、槽位或 `null`，`location` 采用 §8 的源码定位格式或 `null`。有效的需求与契约独立于定位数据。生产者为语义分析期间合法且在生成阶段影响布局或调用的操作登记依赖。

### 解释一个符号为何进入程序

`nvld --request FILE --explain ENTITY` 向 stderr 输出解析路径，stdout 保留机器结果。实体可用限定名或物理符号查询。对项目对象报告引用模块、触发操作、契约、选中的提供者和对象路径。对 `uni` 展示源码入口到 Runtime 绑定的关系。每个抽取成员保存首次触发它的引用及引用对象，沿记录回溯到显式输入即可说明它为何进入镜像。遇到弱定义被后续强定义替换时，显示抽取当时的触发原因和最终地址绑定。失败时也能从已有的阶段记录定位冲突。

## 7. 标准包

| 项目 | 课堂验收安排 |
| --- | --- |
| `uni` | 内建接口和 Runtime 配套提供，默认进入构建与链接 |
| `math` | 首批包含 `abs`、`sin`、`cos`、`sqrt`、`PI`、`E`。角度使用弧度；签名与数值边界由包接口和语言规则固定 |
| `container` | 按讨论结论验收 `stack`、`queue`；其实现依赖的类布局按同一 ABI 检查 |
| 其他包 | `fmt`、`algo`、`random`、`gc`、`os`、`json`、`hash` 可使用同一源码构建和链接入口，按各包验收完成度列入报告 |

后续包管理器接入时，交接点是已物化的源码／接口与相应的对象列表。 `nvld` 以请求中指定的目标对象、SDK 和摘要重建链接决定。

## 8. 诊断

| 退出码 | 场景 | 层级与示例 |
| --- | --- | --- |
| 0 | 链接成功 | 返回主产物 |
| 2 | CLI、请求或 SDK 配置错误 | `NOVA-L-LINK-REQUEST`、`NOVA-L-SDK` |
| 4 | 输入格式、ABI、目标、符号、入口或重定位类型验证失败 | `NOVA-L-OBJECT`、`NOVA-L-ABI`、`NOVA-L-UNDEFINED`、`NOVA-L-DUPLICATE`、`NOVA-L-MAIN`、`NOVA-L-RELOCATION` |
| 5 | 布局或重定位值越界，或者输出发布失败 | `NOVA-L-LAYOUT`、`NOVA-L-RELOCATION-RANGE`、`NOVA-L-OUTPUT` |
| 6 / 7 | 内部错误 / 资源上限或取消 | `NOVA-L-INTERNAL` / `NOVA-L-RESOURCE` |

诊断记录 `code`、`severity`、`message`，有规范对应时带 `clause`。入口重复、ABI 不兼容和符号冲突报告可读限定名及来源对象，保留实测和要求的契约值。`location` 存在时含 `path`、`start`、`end`，端点的 `byte` 从 0 计，`line`、`column` 从 1 计，列按 Unicode 标量计数。无法定位源码时给出对象和符号。重定位诊断附活动节、偏移、类型与目标符号，值越界时附计算值及允许范围。

## 9. 现场验收与实施顺序

| 验收项 | 输入与预期 |
| --- | --- |
| 最小 ELF | `nvld` 直接链接无 libc 的 `_start` 和极小对象，用 Linux 运行器验证退出码 42 |
| 单模块静态程序 | Nova `main` 返回 42；`nvld` 用真实 SDK 生成 ELF，Linux 执行返回 42 |
| ELF 核心 | `.a` 按需抽取与组循环、COMMON／弱定义、COMDAT、GOT、BSS、TLS、初始化数组和 IFUNC 都有独立可运行的用例；覆盖溢出与损坏输入 |
| 归档算法 | 用朴素有序扫描实现同一策略的测试参照，逐例比较抽取顺序和未满足符号；覆盖同名候选、组内反向依赖、过期候选、弱引用、COMMON 覆盖和被丢弃的 COMDAT |
| 产物确定性 | 同一输入开启不同解析并行度时，比较输出 SHA-256 和诊断顺序；与参考链接器比较符号行为、段权限和执行结果 |
| Nova 跨模块 | 应用与库单独编出 `.o`；引用、定义的修饰名一致；循环模块依赖正常闭合 |
| C++ 源码包 | 源码构建 `math` 原生包装和应用，调用 `abs`、`sin`、`cos`、`sqrt` 并校验结果 |
| 入口与 Runtime | 正常低八位、异步入口、`uni` I/O、trap 刷新与非零退出；使用真实 Runtime |
| 类 ABI | 跨模块调用虚方法与访问字段；用同符号、异布局对象复现失配，在布局前拒绝；增加未使用导出后原调用方照常运行 |
| 拒绝用例 | 无入口、多入口、包中入口、原生伪入口、缺失符号、重复强定义、缺失／损坏记录、架构／ABI 不匹配、共享输入 |
| 静态与重试 | `readelf -h -l -d` 显示 ELF64 x86-64 `ET_EXEC` 且无解释器与动态段；失败后旧文件摘要不变 |
| 现场 benchmark | 冷构建从本地源码与锁定 SDK 开始；先对照正确性，再分别计编译、链接、运行。链接端报告读取、解析、布局、重定位及写出耗时，并报告读取／抽取的对象数、归档索引条目数、补丁数和峰值内存 |

第一步固定一套 Linux x86-64 GNU SDK，参考候选为 Debian 12 的 GCC 12／glibc 2.36。编译真实 Runtime 和 `math` 用例，用参考链接器的 map 或抽取日志找到实际使用的 CRT、归档成员与符号，再用 `llvm-readelf` 统计这些对象的重定位、节、TLS、展开和 IFUNC 需求。把 SDK 摘要和需求清单纳入验收。

实施顺序为 ELF reader、符号解析、段布局、最小重定位和写出 → SDK 归档与 GNU CRT 所需能力 → 真实 Nova Runtime 和 C++ `math` → Nova 跨模块契约 → `nvc --emit=exe` 接入。并行的 NVC 前置工作是修复模块身份和生成对象记录。LLD／GNU ld 用于结构与行为对照，正式程序必须由 `nvld` 自己写出。现场 benchmark 沿用 NVC 的正确性参考和规模参数，增加链接耗时及真实目标运行数据。

## 10. 工作区核查结果

- 以现有 `nvc` / LLVM 18 后端生成了 24 个源码用例在两个后端优化级下的共 48 个 ELF 目标。观察到 `R_X86_64_32`、`32S`、`64`、`PC32`、`PLT32`、`REX_GOTPCRELX`，以及 `.eh_frame` 和具合并标记的只读节。这个集合可作为 Nova 对象回归下限。C++ Runtime、CRT 和 libc 的输入另需在真实目标 SDK 上探测。
- 用本机 LLD 18、由 Nova 源码生成的 `basic.o`、最小 `_start` 和四个 Runtime 测试 stub 生成了静态 ELF。ELF 头和程序头检查通过。当前宿主为 macOS arm64，尚未取得 Linux GNU sysroot 与目标运行器，生产 Runtime 的纯静态链接和目标执行待验。
- 用 Clang 18 交叉生成 C++ 与 C ELF 对象。C++ 样例实测包含 COMDAT、`.init_array`、`.eh_frame`、`.tdata`／`.tbss` 与 `R_X86_64_TPOFF32`，C 样例包含 ELF IFUNC，`llvm-ar` 归档索引能找到两类对象提供的符号。固定 GNU SDK 的实际闭包清单仍需在 Linux 生成。
- 对归档工作队列做了强符号模型测试。一个显式双归档环和 10,000 个固定种子的随机输入，其成员抽取顺序及未满足符号集合与朴素扫描一致。弱符号、COMMON、COMDAT 和真实 ELF 输入由 §9 的实现验收覆盖。
- 用独立编译的 C 对照复现了跨对象布局问题。基准与修改后的提供者都导出同一个 `get_point`，调用方的代码只有对该函数的重定位，`Point.x` 偏移已经固定。两组 Linux x86-64 静态 ELF 都由 LLD 18 成功输出。同构的 macOS 对照运行分别返回 42 和 7，证实移动字段可以静默改变结果。这组对照验证了 ABI 检查的动机。Nova 版三组验收用例见 §6。
- 当前 `nvc` 可产出 LLVM IR 加 lowering JSON 清单，后端可产出标准 `.o`。清单保留了部分符号和布局信息，其摘要绑定 IR。对象级记录、完整调用契约和原生接口导入须补齐。
- 当前独立编译还需补 primary 模块选择和外部接口。实际探针中，`libsample.nova` 独立编译导出 `_NV4main9libsample6answer_vE`，与 `appsample.nova` 一起编译却导出 `_NV4main9appsample6answer_vE`。检查到 AST emitter 将声明模块暂设为 `ModuleId{1}`，需要用声明实际归属完成回填。以同一库分别从独立构建和应用依赖构建得到相同符号作为修复门槛。
- 仓库自带的 `eqroot.nova` 也复现了这个问题。产出对象引用 `_NV4main6eqroot4sqrt_fE`，导致调用方按应用模块寻找 `sqrt`。当前 `math` 接口是编译器内合成的声明表，含 `sqrt`、`abs` 等六个函数。课堂版需用同一份接口驱动声明、C++ 包装和对象记录，并补齐三角函数与常量。
- 本地 `nvld` 仓库没有提交。远端读取受本机代理连接故障影响，未确认远端状态。

§5 的平台规则可对照 [ELF gABI 节与 COMDAT](https://gabi.xinuos.com/elf/03-sheader.html)、[符号表](https://gabi.xinuos.com/elf/05-symtab.html)、[程序头](https://gabi.xinuos.com/elf/07-pheader.html) 和 [AMD64 psABI](https://gitlab.com/x86-psABIs/x86-64-ABI)。归档顺序与组语义见 [GNU ld](https://sourceware.org/binutils/docs/ld/Options.html)，COMMON 抽取规则见 [LLVM 的兼容性讨论](https://reviews.llvm.org/D86142)，反向依赖语义见 [LLD 文档](https://lld.llvm.org/ELF/warn_backrefs.html)。GNU CRT 的初始化数组及 IFUNC 处理见 [glibc libc-start.c](https://codebrowser.dev/glibc/glibc/csu/libc-start.c.html) 与 [x86-64 dl-irel.h](https://codebrowser.dev/glibc/glibc/sysdeps/x86_64/dl-irel.h.html)。
