# 编码规格与完整交付清单

本文是完整实现的工作分解，不是多个缩减产品。所有步骤最终汇入同一个 NVLD 可执行程序和相应 LLD 研究路径。本文保留已认可的交付范围；实际编码与检查进度见[实现记录](../implementation-status.md)。

## 1. 仓库与构建

```text
CMakeLists.txt / CMakePresets.json
include/nvld/
  Linker.h / Request.h / Result.h
  support/{Ids,ArrayView,ByteRange,Checked,Json,Sha256,Diagnostics,TaskExecutor}.h
  input/{Snapshot,InputGraph,Elf,Archive,Object}.h
  resolve/{Symbol,Resolution,Reason,Observer}.h
  nova/{Record,Identity,Contract,Validator}.h
  target/{RelocExpr,ResourceRequest,Transform,TargetRules}.h
  image/{Chunk,Recipe,AddressMap,ImagePlan,Patch,Publisher}.h
  research/{AlignScan,Certificate,StartupProfile,SectionOrder}.h
lib/
  support/{Checked,Json,Jcs,Sha256,Utf8,File,Diagnostics,TaskExecutor}.cpp
  driver/{Request,Sdk,Options}.cpp
  input/{Snapshot,ElfReader,ArchiveReader,ObjectPreparation}.cpp
  resolve/{Symbols,Groups,ArchiveResolver,Resolution,Reasons}.cpp
  nova/{Record,Identity,Contracts,Validator,Entry}.cpp
  target/amd64/{Rules,TlsTransforms,Ifunc}.cpp
  image/{Resources,EhFrame,Tls,Sections,Recipe,Layout,AddressMap,Fixups,
         SymbolTable,ElfWriter,Inspector,Publisher}.cpp
  research/{AlignScan,CertificateFormat,CertificateRecorder,
            CertificateValidator,DecisionReplay,StartupProfile,JointOrder}.cpp
  Linker.cpp
cli/main.cpp
adapters/lld/{README.md,patches/,manifest-tools/}
tools/{probe_novelty.py,sdk-inspect.py,profile-import.py}
tests/{support,input,resolve,nova,image,amd64,research,integration,fixtures}
benchmarks/{workloads,edit-traces,profiles,run.py}
docs/{architecture,engineering-contract.md,evidence}
```

这是职责级文件清单；小文件可以合并，单文件不得重新长成包含解析、布局和写出的巨型驱动。

CMake target：`nvld_support`、`nvld_algorithms`、`nvld_core`、`nvld`。support 仅含通用设施；algorithms 包含与目标／ELF 解耦的 N1 和 N3 核心；core 组合输入、解析、Nova、目标、image 与 N2；CLI 依赖 core。测试按领域链接相应 target，不需要每次启动 CLI。

宿主支持 Linux／macOS 的 Clang 或 GCC C++17，使用 POSIX 文件事务；目标产物始终是 Linux x86-64。当前不承诺 MSVC／Windows 宿主。Clang／GCC 的 128 位整数在封装层使用，C++17 标准层面提供相同受检接口。

不依赖 LLVM／LLD 运行库，不在配置时下载依赖。JSON、UTF-8、JCS、SHA-256 和 SemVer 均由小型 support 模块提供；当前协议限制精确整数，避免需要一般浮点 JSON 规范化。输出字段和未知可选扩展的处理按规范固定，不以通用 JSON 功能膨胀接口。

预设 `clang-debug`／`clang-release`，Debug 开启内部断言与可选 ASan／UBSan；Release 不删除必须的输入／范围检查。core 公共 API 一次调用返回 `LinkResult`，不会强制进程退出。CLI 负责信号转取消标记、stdout JSON 和退出码。

## 2. 核心代码预算

| 部分 | 预算 | 必须包含 |
| --- | --- | --- |
| support | 3.0k | JSON/JCS、Unicode、摘要、受检算术、文件事务、错误、线程任务 |
| request／SDK | 1.6k | schema、能力、目标、版本、输入图、别名与路径 |
| ELF／归档／对象模型 | 2.8k | 扩展索引、RELA、组、索引和局部准备 |
| 解析与因果记录 | 3.5k | 符号转移、组试算、归档闭包、组循环、合成预留 |
| Nova ABI | 2.0k | 帧、实体、契约、实际提供者、类布局和入口 |
| image／synthetic／写出 | 4.5k | EH、TLS 模板、输出配方、计划、符号表、复读与发布 |
| AMD64 | 3.0k | 重定位分类／求值、必要 TLS 等长模板、IFUNC |
| 三项创新 | 4.0k | N1、N2 证书／恢复、N3 profile／确定性搜索 |
| core 组装与 CLI | 0.6k | 生命周期、阶段调度、机器结果 |
| 合计 | 25.0k | 自有核心代码，非验收替代物 |

测试、采集／运行脚本、benchmark、文档和 LLD 适配单独计数。预算是实现规模约束，不保证每一栏恰好达到该数字；若 SDK 闭包暴露必要的新语义，增加实现并记录预算变化，不删除功能来凑行数。

## 3. 核心 API 的交付形式

`include/nvld/Linker.h` 提供：

```cpp
struct LinkInvocation {
  NormalizedRequest request;
  InputProvider* inputs;
  OutputProvider* outputs;
  CancellationToken* cancellation;
  TraceSink* trace;
};
struct LinkResult {
  LinkStatus status;
  std::vector<Diagnostic> diagnostics;
  Optional<ExecutableOutput> primary;
};
LinkResult link(LinkInvocation invocation);
CapabilityDocument capabilities();
```

指针仅表示调用方提供的接口引用，生命周期必须覆盖同步 `link` 调用，不转移所有权。生产 CLI 使用文件系统 provider，单元测试可使用内存 provider。`link` 不在返回后保留后台线程，不缓存调用方缓冲地址。

capabilities 声明目标、Nova ABI／Runtime、link operation 和三个优化版本；资源或格式未实现时不提前宣称能力。JSON adapter 与核心 domain 结构分开，测试可直接构造正常化请求，但仍受核心不变量检查。

## 4. 完整功能矩阵

| 领域 | 最终必须实现 | 明确不承诺 |
| --- | --- | --- |
| 输入 | ELF64 LE ET_REL、RELA、GNU/SysV 普通 ar、组／重复归档位置、扩展节／符号索引 | REL、CREL、thin／BSD archive、嵌套归档、共享输入、bitcode |
| 符号 | 强弱、GNU_UNIQUE 静态政策、COMMON／TLSCOMMON、绝对／局部／节符号、可见性、重复与未定义错误 | 动态抢占、版本脚本／动态符号版本、允许任意重复定义 |
| 节 | COMDAT、现代 init arrays、普通未知分配节、SHF_LINK_ORDER、BSS、TLS、EH、必要 GNU notes | 通用脚本、旧式非空 ctors/dtors、gnu.linkonce 兼容、GC／ICF／字符串折叠 |
| 目标 | AMD64 small model、当前规则表、LE／IE TLS及常规 GD／LD／TLSDESC→LE、静态 IFUNC | 大模型、APX 新 relocation、PIE／DSO／动态装载器 relocation |
| 输出 | 直接生成静态 ET_EXEC、R／RX／RW、TLS／EH／RELRO／非执行栈、symtab、受检补丁、原子发布 | 动态段／解释器、保留 DWARF debug、输入编译器版本 comment |
| Nova | 独立对象、记录／契约／布局／入口、当前真实 Runtime、uni 与 C++ math | 原生类／借用／异常跨语言 ABI、二进制 Nova 模块归档、nvp 包解析 |
| N1 | 纯 run scan、顺序基线、覆盖／回退可见、布局确定性 | 任意脚本／变长节的通用并行求解 |
| N2 | 正负查询证书、shape、验证／恢复、配置模式、复杂语义可观测回退 | 旧地址／旧输出块复用、未验证读集下强行命中 |
| N3 | profile 绑定、domain、纯试探布局、固定点目标、确定性搜索、最终目标复核 | 运行时自动调优、跨权限混放、把代理目标等同于启动收益 |

所有固定 SDK 实际需要的输入能力必须落在左栏；若闭包出现右栏内容，当前 SDK 不符合选定 profile，必须调整 SDK 构建或经设计变更扩展能力，不能仍称“完整通过”。这项约束在实现开始前的 SDK 物化任务中落实。

## 5. 实现依赖与工作顺序

| 顺序 | 核心工作 | 对后续提供的稳定接口 |
| --- | --- | --- |
| I0 | build／support／request／SDK、固定环境清单 | Result、受检范围、快照、配置与输入图 |
| I1 | reader、PreparedObject、组／符号／归档解析、Reason | ResolvedLink、ObjectStore、observer；解析时即集成可记录边界 |
| I2 | Nova 记录、入口与 NVC 对接 | ValidatedProgram，真实 ABI 不再是事后附加校验 |
| I3 | AMD64 分类、EH／TLS／IFUNC、资源／合成节 | ResourcePlan、TransformPlan、RangeConstraintSet |
| I4 | 输出配方、顺序布局、地址映射、补丁、写出／复读／发布 | 完整非优化链接路径，纯 TrialLayoutEngine |
| I5 | N1、N2、N3 完整实现与独立开关 | 研究接口在普通核心上运行，全部观测齐备 |
| I6 | LLD 三项适配和通用采样／manifest 工具 | 与固定 LLD 基线分别比较的实现路径 |
| I7 | 真实 SDK／Runtime／包与全部实验材料收尾 | 最终工具链与三项双系统验收 |

I1 就设计并使用 observer、I3/I4 就建立纯布局接口，不能等 I5 才修改核心所有权。I0–I7 是一个完整实现的依赖顺序，不生成多个范围逐渐扩张的发布承诺。

编码过程中仍必须运行与改动对应的正确性检查；用户所说“验证后面做”在本设计轮的含义是暂不启动实验，不是允许生产代码完成后才第一次发现基础 ELF 损坏。系统收益验证和最终消融集中在 I7。

## 6. 跨仓库交接

### 6.1 NVC 生产者

NVC 负责真实声明模块身份、primary 模块独立输出、规范修饰名、稳定包身份、物理调用／存储契约、完整冻结类布局和生成操作的 uses 证据。当前 `TypedAST.h` 已有 `primary_modules`，lowering 检查该集合；应修复上游真实身份／选择路径，不能重新发明平行字段。

编译器交付标准 ET_REL 及 `.nova.abi`；IR 与 lowering JSON 不能仅换扩展名冒充对象记录。后端适配层按约定写入记录，编译器驱动核对 NVLD capabilities，规范化请求路径并核验依赖构建清单。

`nvc --emit=exe` 是唯一用户常规入口。纯原生包装生成器使用同一接口声明源生成 wrapper 和契约，避免两个手写签名表不同步。首次 math 内容沿用工程契约，链接器不负责数学函数实现。

### 6.2 SDK 构建产物

SDK 发布必须包括 descriptor、全部文件摘要、target／Runtime 版本、CRT 和归档顺序、合成符号配方、编译选项及实际闭包能力清单。构建器调用匹配目标工具链查询具体 CRT／库文件，不能在链接运行时搜索本机默认安装。如果查询结果是 GNU 链接脚本文本，SDK 构建器须将其物化为真正归档路径及显式 group；脚本不传给 NVLD。

清单还需记录 TLS 模型／是否 PIC、CET／ISA 要求、C++ ABI、libgcc／unwind 依赖、目标 kernel baseline 与静态 libc 身份。输入支持矩阵由这些实物与本目录交叉核对；SDK 的字节摘要留待物化，架构不编造占位值当作已锁定环境。

### 6.3 Profile 与 LLD 工具

`profile-import.py` 消费采集轨迹、参考 build identity 与 link map，产出当前 profile schema；`sdk-inspect.py` 产出能力清单和归档成员来源。二者是构建／实验工具，不被生产链接器作为隐式子进程调用。

LLD patches 固定 base commit，每个 N1/N2 适配可分别开关；N3 外部排序路径保留生成的 manifest 和实际 ELF 回读。适配器与 LLVM 的许可证、测试和构建方式保持其上游规则；NVLD 不将 LLVM 源码复制为自己的无来源实现。

## 7. 设计后的验收合同

设计轮只作结构、引用与内部一致性审查。实现后的检查至少分为：

- parser／算术／JSON 受损输入与拒绝路径，补充 fuzz harness；
- 真实 ELF／归档符号和组选择，朴素策略参照与系统链接器的行为差分；
- 当前目标 TLS／IFUNC／EH／初始化／C++ 静态运行；
- Nova 身份／入口／函数与布局失配；
- 并行度、缓存命中／失效、N3 开关及失败重试的确定性；
- 固定 Linux 负载上的分阶段耗时、三项单独与组合消融及真实启动。

每项已有需求都必须能追到具体测试领域。不会以“代码写到 25k”替代 Runtime 执行、ABI 失败案例或三个研究设计的双系统结果。最终报告分别标记功能完成、研究接入和收益结论，不把架构设计文件标记为已实现。
