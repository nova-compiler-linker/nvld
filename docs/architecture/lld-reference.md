# LLD 参考与架构取舍

## 1. 固定来源

源码快照：LLVM `8345985565b9c9eb8bc9199eac2242dc5af1acbc`。本轮读取 16 个源码文件，原始 URL、字节摘要与行数记录在 [source manifest](lld-source-manifest.json)。源码下载到临时目录供阅读，没有把上游实现拷入 NVLD 生产代码。

网页缓存展示可能与固定提交的原始文件行数不同；文件身份以 manifest 的 URL 和 SHA-256 为准。引用函数名而非依赖会随网页版本变化的行号。原有 LLD 18.1.8 仅为旧探针基线，不代表现代 LLD 的架构／性能上限。

## 2. 读到的结构与 NVLD 决定

| 固定源码 | 参考观察 | NVLD 采用／调整 |
| --- | --- | --- |
| [Driver.cpp](https://github.com/llvm/llvm-project/blob/8345985565b9c9eb8bc9199eac2242dc5af1acbc/lld/ELF/Driver.cpp) | `LinkerDriver::link` 组织输入、目标、节处理与 writer | 保留集中编排，拆成有所有权的阶段产品；不携带 LTO／DSO 路径 |
| [InputFiles.h/.cpp](https://github.com/llvm/llvm-project/blob/8345985565b9c9eb8bc9199eac2242dc5af1acbc/lld/ELF/InputFiles.cpp) | `ObjFile::parse` 决定组去留；`parseLazy` 登记后可触发抽取 | 局部准备与全局提交明确分离，候选试算组不能提前污染全局 |
| [Symbols.h/.cpp](https://github.com/llvm/llvm-project/blob/8345985565b9c9eb8bc9199eac2242dc5af1acbc/lld/ELF/Symbols.cpp) | `resolve/shouldReplace` 集中处理定义优先级，地址求值另有语义 | 用显式转移表和 DefinitionRef，区分定义来源、最终 VA 与 IFUNC resolver |
| [SymbolTable.cpp](https://github.com/llvm/llvm-project/blob/8345985565b9c9eb8bc9199eac2242dc5af1acbc/lld/ELF/SymbolTable.cpp) | 名称查找与稳定 Symbol 对象相联 | NameId／SymbolId 加顺序表，不使 hash 遍历成为输出顺序 |
| [InputSection.h/.cpp](https://github.com/llvm/llvm-project/blob/8345985565b9c9eb8bc9199eac2242dc5af1acbc/lld/ELF/InputSection.h) | 普通、合成、merge、EH 等节有不同处理，原索引和映射重要 | 普通 chunk＋特殊处理器＋AddressMap；不按普通平移处理 EH 洞 |
| [OutputSections.cpp](https://github.com/llvm/llvm-project/blob/8345985565b9c9eb8bc9199eac2242dc5af1acbc/lld/ELF/OutputSections.cpp) | 输出聚合需要类型／flags 和成员约束 | 先构造规范化输出 key／配方，再选择合法顺序 |
| [LinkerScript.cpp](https://github.com/llvm/llvm-project/blob/8345985565b9c9eb8bc9199eac2242dc5af1acbc/lld/ELF/LinkerScript.cpp) | `assignOffsets/assignAddresses` 同时涉及 dot、表达式、TLS 和状态 | NVLD 使用固定配方；LLD N1 只替合格 run，保留外围状态 |
| [Writer.cpp](https://github.com/llvm/llvm-project/blob/8345985565b9c9eb8bc9199eac2242dc5af1acbc/lld/ELF/Writer.cpp) | synthetic、扫描、地址相关内容和文件偏移有先后约束，通用路径可能反复定址 | NVLD 先冻结资源，采用等长目标变换，使固定目标只需一次正式定址 |
| [Relocations.cpp](https://github.com/llvm/llvm-project/blob/8345985565b9c9eb8bc9199eac2242dc5af1acbc/lld/ELF/Relocations.cpp) | 扫描、表达式与资源需求不能等到写字段才决定 | NVLD 扫描生成 ResourcePlan／RangeConstraintSet，求值生成 PatchPlan |
| [Arch/X86_64.cpp](https://github.com/llvm/llvm-project/blob/8345985565b9c9eb8bc9199eac2242dc5af1acbc/lld/ELF/Arch/X86_64.cpp) | TLS 转换匹配指令组合，普通算式不足以处理 GD／LD | 目标模块维护等长模板、消耗 relocation 和字段约束，提前形成有效依赖 |
| [SyntheticSections.cpp](https://github.com/llvm/llvm-project/blob/8345985565b9c9eb8bc9199eac2242dc5af1acbc/lld/ELF/SyntheticSections.cpp) | EH/GOT 等内容分别有固定大小与定址后内容 | 分离 SyntheticRecipe 与 materialize；FDE 表排序不改变已冻结大小 |
| [BPSectionOrderer.cpp](https://github.com/llvm/llvm-project/blob/8345985565b9c9eb8bc9199eac2242dc5af1acbc/lld/ELF/BPSectionOrderer.cpp) 与 [公共 BP](https://github.com/llvm/llvm-project/blob/8345985565b9c9eb8bc9199eac2242dc5af1acbc/lld/include/lld/Common/BPSectionOrdererBase.inc) | 现有 section 排序与公共算法通过适配接口连接 | N3 核心与 ELF 模型解耦，采用阶段预算耦合目标，保留现有排序作参照 |

这些是阅读后形成的 NVLD 设计选择，不声称全部与 LLD 实现一致。尤其归档顺序、TBSS 排布、调试剥离、IFUNC canonical 政策和固定脚本替代均有显式自己的边界。

## 3. 为什么没有照搬 LLD 的全部复杂度

NVLD 当前只支持一个静态 AMD64 目标，不承担多目标模板实例化、LTO、共享库抢占、动态符号版本、通用链接脚本和变长松弛。这些分支不进入核心对象模型，避免在约 25k 行里假装实现通用 LLD。

同时，GNU 静态 SDK 真正使用的初始化、TLS、IFUNC、EH、COMMON／COMDAT 仍是必须实现的核心能力，不能以架构简化为由删除。具体需求由 SDK 字节清单物化，处理规则在本目录已定义。

## 4. 外部语义依据

- [ELF gABI 程序头](https://gabi.xinuos.com/elf/07-pheader.html)：LOAD、TLS、文件／内存大小与对齐同余。
- [AMD64 psABI 项目](https://gitlab.com/x86-psABIs/x86-64-ABI)：目标 relocation 与 TLS 语义；固定 LLD AMD64 源码为具体实现参照。
- [glibc 2.36 libc-start.c](https://github.com/bminor/glibc/blob/glibc-2.36/csu/libc-start.c) 和 [x86-64 dl-irel.h](https://github.com/bminor/glibc/blob/glibc-2.36/sysdeps/x86_64/dl-irel.h)：静态 IRELATIVE 表由 CRT 启动执行。
- [RFC 8785](https://www.rfc-editor.org/rfc/rfc8785)：Nova 对象记录的 JCS 规范化。
- [LLD warn-backrefs](https://lld.llvm.org/ELF/warn_backrefs.html)：两套归档语义不能相互替代。

本轮没有重跑旧 novelty 探针、启动 benchmark 或 Linux Runtime 验收；这些仍是实现后的任务。
