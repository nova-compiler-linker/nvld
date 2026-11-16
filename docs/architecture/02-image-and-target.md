# 镜像、AMD64 目标与 ELF 发布

本文固定 P5–P10。资源规划只消费已通过 ABI 的对象；所有输入字节保持只读，所有输出写入都由明确归属的区间负责。

## 1. 数据产品与坐标

```cpp
struct ResourcePlan {
  std::vector<ResourceSlot> slots;
  std::vector<SyntheticRecipe> synthetic;
  std::vector<TransformPlan> transforms;
  EhFramePlan eh;
  TlsRecipe tls;
  SectionMapSeed maps;
};
struct OutputSectionRecipe {
  OutputSectionId id;
  NameId name;
  uint32_t type;
  uint64_t flags, alignment;
  SegmentClass segment;
  std::vector<ChunkId> chunks;
  OrderConstraint constraint;
};
struct ImagePlan {
  std::vector<OutputSectionPlacement> sections;
  std::vector<SegmentPlacement> segments;
  AddressMap addresses;
  HeaderPlan headers;
  SymbolTablePlan symbols;
  uint64_t fileSize;
};
```

`Chunk` 是普通输入节、EH 记录区间、COMMON 合成分配或合成节的写出单元。普通输入节整体复制；只有已注册特殊处理器能拆分。合成资源的个数与字节数在 P5 确定，N3 只能改变允许的 chunk 次序。

四种坐标使用不同类型：`InputOffset`、`OutputOffset`、`FileOffset`、`VirtualAddress`。另设 `TlsOffset`，绝不把 TLS 符号的值当作普通 VA。`AddressMap` 提供：

```cpp
Result<MappedLocation> mapInput(InputSectionId, InputOffset);
Result<VirtualAddress> addressOf(SymbolRef, int64_t addend, AddressUse);
Result<TlsOffset> symbolTLS(SymbolRef);
Result<FileOffset> patchSite(InputSectionId, InputOffset, uint32_t width);
```

普通节采用常量平移；EH／特殊重写采用有序不相交区间映射。对洞、丢弃区间或越界查询返回错误，不回退到旧 offset。`addressOf` 返回已包含 addend 的地址项，调用者不得再加一次 A。普通仿射节可直接平移；对 STT_SECTION 引用重写后的 EH 等非仿射节，必须先把符号偏移与 addend 组合成原输入位置再映射，不能用“新 section 起点＋旧 offset”跨过被删除记录。普通仿射表达式允许 ABI 规定的负 addend／PC bias，不能把 -4 一概当作非法输入偏移；非仿射表达式落到无映射洞时明确拒绝。`AddressUse` 区分普通地址、IFUNC canonical 地址与 resolver 原始地址，防止把 resolver 写进普通调用槽。

## 2. 资源扫描与大小冻结

扫描顺序固定为 `(ObjectId,input section index,relocation ordinal)`；每个重定位由 `Amd64Rules::classify` 生成表达式、类型约束、资源请求和可能的等长变换。

GOT 资源按 `(SymbolRef,SlotKind)` 去重，顺序使用首次需求位置。`SlotKind` 至少有 `Address`、`TpOffset`、`IfuncResolverResult`；即使同一名字也不能混用这些槽。IFUNC canonical stub 和 `.rela.iplt` 项各按同一稳定顺序分配。

`TransformPlan` 包含源输入区间、原字节模式、被消耗的重定位集合、输出等长模板和需要填入的表达式。变换之间或变换与普通补丁不允许重叠；被消耗的原重定位不再单独写入。

扫描结束后一次性冻结 GOT／IPLT 槽数、COMMON、TLS 模板结构、EH 记录集合、输出符号／字符串表项数和全部 synthetic 大小。任何后续“新增一条 GOT 项”的动作是内部错误。

## 3. 输入节分类与特殊处理器

| 输入类别 | 输出政策 | N3 可重排性 |
| --- | --- | --- |
| `.text`、普通 `.text.*` | 按 AX 合并到 `.text`，保留输入顺序作为默认 | 仅约束允许的普通函数节 |
| `.rodata`、普通 `.rodata.*` | 按只读 PROGBITS 合并 | 普通只读对象节允许 |
| `SHF_MERGE/SHF_STRINGS` | 校验 entsize／字符串单元，保留原节字节和相对位置；输出不宣称实际做了 merge | 整节可移动，不能拆字符串或常量 |
| `.init`、`.fini` | 独立 AX 输出节，按完整 CRT／对象顺序拼接 | 固定 |
| preinit／init／fini arrays | 输出对应 SHT 数组节；数字优先级升序、相同优先级稳定；运行时逆序 fini 由 CRT 执行 | 固定 |
| `.data.rel.ro*` | RW 段 RELRO 前缀 | 固定，当前 N3 只研究 R／RX |
| `.data`、普通可写节 | RW 文件数据 | 固定 |
| `.tdata*`、`.tbss*` | 唯一 TLS 模板及相应 SHT 属性 | 固定 |
| 普通 BSS／COMMON | RW 零填充尾部 | 固定 |
| `.eh_frame`、`.eh_frame_hdr` | 记录级处理／重建 | 固定 |
| `.gcc_except_table*` | 原字节及重定位保留，尊重关联／对齐 | 固定 |
| `.note.GNU-stack` | 汇总栈政策，不复制；要求可执行栈时拒绝 | 不适用 |
| 普通 SHT_NOTE | 校验边界后按 R 属性保留；ABI tag 归并，输入 build-id 剥离 | 不适用 |
| `.note.gnu.property` | 目标专用归并，不原样拼接冲突承诺 | 不适用 |
| `.gnu.warning*` | 消费 warning 文本；实际引用该名字时产生结构化警告，不装载 | 不适用 |
| `.nova.abi`、`.llvm_addrsig`、`.comment` | 元数据消费或已知可忽略；不装载、不保留编译器标记 | 不适用 |
| `.debug*`、其关联重定位／压缩调试节 | 当前输出政策统一剥离调试内容；仍保留静态符号表 | 不适用 |
| 未知普通分配 PROGBITS／NOBITS | 按权限、TLS 类别、类型及原名建立独立输出节，稳定排序 | 默认固定 |
| 未知特殊类型／必须理解的处理器标志 | 明确拒绝，提供对象、节及标志 | 不适用 |

`.ctors/.dtors` 的非空旧式列表、`.gnu.linkonce.*`、动态版本节、dependent-library 自动选库、LTO 专用节等不以“未知普通节”悄悄接受。固定 GCC 12 SDK 使用现代 COMDAT／初始化数组；若 SDK 实际闭包含这些旧机制，必须补对应处理器和能力，不能声称通用 GNU 兼容。

普通 note 的最终规则：输入 `.note.gnu.build-id` 一律剥离，防止把旧输入身份当作产物身份；GNU ABI tag 合并为相同 OS 的最高最低版本要求，与目标部署基线冲突时拒绝；其他合法厂商 note 原样稳定保留。非空 note 输出 PT_NOTE；合并的 GNU property 需要时另输出 PT_GNU_PROPERTY，程序头数量在 P6 前确定。

`SHF_LINK_ORDER` 不允许自由排序：先按关联目标的最终逻辑次序稳定排列，在目标被丢弃时一起处理；N3 将目标及关联约束视为固定单元。目标节缺失或循环关联拒绝。输出 key 至少含规范名、类型、有效 flags、entsize 策略；不同权限不因名字相同而合并。

预定义节族校验其类型／权限相容性，不能允许名为 `.rodata` 的 WAX 内容获得特殊待遇。普通 W+X 分配输入直接拒绝。数组大小必须是 8 的倍数，相关地址重定位宽度受检。

## 4. EH 与异常展开

`EhDecoder` 支持 ELF64 输入中常见 DWARF32／DWARF64 长度记录、CIE 版本 1／3／4、`z` augmentation 下 `R/P/L/S` 及未扩展基础形式，受检解析 ULEB／SLEB 和指针编码。未知 augmentation 或不可重写编码明确报错，不猜字段偏移。指针字段支持 absptr、固定宽度 udata/sdata 2／4／8、pcrel、保留 indirect 语义和 omit；不接受需要改变字段长度的 LEB 指针编码。CIE 的 code/data alignment 等非地址 LEB 字段照常解析。版本 4 要求 address-size=8、segment-selector-size=0。

保留策略：以对象组去留判定 FDE 对应代码是否保留，只保留有效 FDE 与其引用的 CIE。无普通 GC，因此普通已纳入代码不会因 profile 冷而丢弃。CIE 可不去重，避免额外语义与重定位等价判定。

P5 按对象／记录顺序规划保留 CIE／FDE、必要记录对齐和最终零终止记录；建立原 offset 到新记录 offset 的映射。FDE 的 CIE 引用重新编码，不再作为普通输入字节复制。指针字段以原 relocation／编码语义生成表达式，不能把变化后仍需重定位的 pcrel 字段当作常量。

`EhFrameHeaderPlan` 使用 version=1、pcrel sdata4 指向 `.eh_frame`、udata4 计数、datarel sdata4 的 `(initial_pc,fde)` 表。大小在 P5 按保留 FDE 个数固定；P8 计算 PC、稳定排序并填表。不可表示的 32 位差值报范围错误，不改变表编码导致重新布局。

LSDA 与 personality 的有效引用在 P3 已形成需求。普通 `.gcc_except_table` 保留并应用当前地址重定位。输出 `PT_GNU_EH_FRAME` 覆盖 `.eh_frame_hdr`；`__EH_FRAME_BEGIN__` 等 CRT 自有标志保留其真正所有权。

`.eh_frame` 内部 CIE 链接字段由 EH 处理器独占；同一字段不得再由普通 patch 覆盖。任何保留记录引用到未映射洞或已丢弃本地代码时，给出有来源的错误。

## 5. TLS：模板、符号与必要转换

### 5.1 唯一 TLS 模板

所有已纳入 STT_TLS 定义属于静态主程序一个 TLS 模块。TLSCOMMON 与普通 COMMON 分开。先布局所有 `.tdata` 文件字节，再按各自对齐布局 `.tbss`／TLSCOMMON；模板起点对齐 `tlsAlignment=max(input alignments)`。

```text
tlsOffset(sym) = input's TLS placement + st_value
tlsMemorySize = end(.tbss) - start(template)
tlsBlockSize = align_up(tlsMemorySize, tlsAlignment)
tpOffset(sym) = tlsOffset(sym) - tlsBlockSize
```

模板起点模最大对齐为零，故本目标无需另加非零 first-byte offset。普通 TLS 符号输出 `st_value=tlsOffset`、`st_type=STT_TLS`；访问位置使用上式，不能输出模板 VA 当作 TLS 值。特殊 `_TLS_MODULE_BASE_` 使用明确目标规则，不套普通符号公式。

`PT_TLS` 的 p_filesz 仅含模板文件数据，p_memsz 含 TBSS，p_align 为 TLS 最大对齐。CRT／glibc 根据该程序头建立线程 TLS；NVLD 不自行生成线程控制块，也不把模板地址当作运行时线程变量地址。

### 5.2 支持的访问模型

- LE：处理 `TPOFF32/64`；按实际有符号位宽检查。
- IE：`GOTTPOFF` 指向独立 TpOffset GOT 槽，槽中填入 64 位 TP 偏移。保留原 IE 指令即可，不需要为性能做 IE→LE。
- GD／LD：针对固定 GNU／Clang 常规指令配对，实施等长 GD→LE、LD→LE，LD 后续 DTPOFF 使用 TP 相对语义。P3 已识别且消耗对 `__tls_get_addr` 的配对需求。
- GNU2 TLSDESC：支持已识别的 `GOTPC32_TLSDESC`＋`TLSDESC_CALL` 常规序列，等长转换为 LE；不生成需要动态加载器执行的 descriptor。

模板精确规定 opcode／prefix、重定位类型、addend、相对位置、寄存器约束、消耗区间和最终填值位置。模板表位于 AMD64 子模块，JSON 和布局器不硬编码字节模式。先比较原字节，匹配失败时明确拒绝；不能把任意 TLSGD 重定位简单改算成 TPOFF32。

大模型 TLS 指令、APX 新 relocation 编码和不符合模板的手写组合在当前固定 SDK 能力之外。只要 SDK 闭包需要某种变体，必须扩充模板表；不得靠静态库中恰好存在 `__tls_get_addr` 就当作 GD 转换正确。

## 6. 静态 IFUNC

`STT_GNU_IFUNC` 定义的原始 `st_value` 是 resolver 入口。本静态目标为每个实际使用的 IFUNC 创建：

1. RX `.iplt` 中一个 16 字节 canonical stub：`jmp *disp32(%rip)` 加确定性填充。
2. RW／RELRO `.igot.plt` 中一个 8 字节 resolver-result 槽，初始为零。
3. R `.rela.iplt` 中一个 `Elf64_Rela`，类型 IRELATIVE、符号索引 0，r_offset 为槽 VA、r_addend 为 resolver VA。

普通调用和函数地址使用同一个 canonical stub，保证在本策略内的地址一致性。普通 GOT 地址槽若引用 IFUNC，填 canonical stub 地址；`.igot.plt` 则由 glibc 启动 resolver 填真实实现地址，不混用两类槽。

`__rela_iplt_start/end` 是合成隐藏边界，空范围两端相同。没有 `PT_DYNAMIC` 不妨碍静态 CRT 读取这段表；表项的执行者是匹配 SDK 的 glibc，链接时绝不执行 resolver。启动前调用 IFUNC 的行为由 CRT／SDK 顺序负责。

IFUNC resolver 的 ELF 符号类型仍为 IFUNC，输出静态符号值保留 resolver 地址；重定位求值对 `AddressUse::Canonical` 明确返回 stub，`AddressUse::Resolver` 返回原定义。map 同时显示两者，不能用一个含糊的 Symbol.value 表达全部用途。

该政策不支持以函数指针相等性比较 resolver 返回的内部实现与 IFUNC API 名称来获得额外保证。输入若要求动态 IRELATIVE／COPY／JUMP_SLOT 等装载器语义，拒绝；唯一装载后补丁是本节由静态 CRT 消费的 IRELATIVE 表。

## 7. 输出配方、段与文件布局

### 7.1 固定输出顺序

目标最大装载页和普通页均固定 4 KiB，image base 为 `0x400000`，small code model，关键地址和 PC 相对距离逐项检查。高于本目标可表示距离的镜像直接诊断，不自动生成长跳板改变代码大小。

| 区域 | 内容顺序 | 权限 |
| --- | --- | --- |
| 首个 LOAD | ELF 头、程序头、保留 note、`.rodata`／其他只读普通节、EH、`.rela.iplt` | R |
| 第二 LOAD | `.init`、`.text`／其他 AX 普通节、`.iplt`、`.fini` | RX |
| 第三 LOAD 前缀 | `.data.rel.ro`、preinit／init／fini arrays、`.got`、`.igot.plt`，末尾补齐 RELRO 页 | RW，启动后可保护 |
| 第三 LOAD 后缀 | 普通 `.data`／其他文件数据、最后的 `.tdata`，随后 `.tbss`、普通 BSS 与 COMMON | RW |
| 装载范围外 | `.symtab`、`.strtab`、`.shstrtab`、节头 | 不装载 |

空 LOAD 不输出。`PT_PHDR` 指向映射在首个 LOAD 内的程序头，`e_entry` 指向 `_start`。`PT_GNU_STACK` 为 RW、无 X；有 TLS／EH／RELRO 时分别输出相应程序头。无 `PT_INTERP`、`PT_DYNAMIC`、dynsym 或动态 hash。

为保持简单且无重叠，NVLD 将 TLS 模板放在 RW 文件数据末尾，让 `.tbss` 与后续普通 BSS 都处于 RW 的零填充尾部；不采用 LLD 允许 TBSS VA 与后续非 TLS 内容重叠的更紧凑策略。这是一项固定布局选择，不影响 TLS offset 语义。没有 TLS 文件字节时仍正确生成 p_filesz=0 的模板。

RELRO 范围从第三 LOAD 起点到 RELRO 前缀补齐页末，普通可变数据从下一页开始；是否实际 mprotect 由静态 SDK 负责。若没有 RELRO 内容不生成空保护范围。

### 7.2 地址计算规则

输出节的最大对齐由其全部 chunk 决定，先按该对齐确定输出节起点，再以节内偏移从零计算输入节位置。因此 N1 的 run 坐标固定为节内偏移，run 中间起点可以不是整块最大对齐的倍数。

文件游标和虚址游标分别维护。在同一文件支持的 LOAD 内，`VA-fileOffset` 差为常量；新 LOAD 的 fileOffset 与 VA 同余于该段 p_align，p_align 为页大小和成员节对齐的最大值。若某输入节对齐大于 4 KiB，则相应 LOAD 也提高对齐，同余条件仍须成立。

文件数据结束后才进入该 LOAD 的 NOBITS 尾部，只推进 mem cursor。后续不可再向该 LOAD 加文件支持节。`.tbss` 与 `.bss` 的内存洞必须在 p_memsz 内，不能让节头、符号表等文件尾部落入该 LOAD 的文件范围。

程序头数量由已知段／TLS／EH／RELRO／note 存在性先算出；输出头尺寸在定址前固定。静态符号表和字符串表数量同样提前固定，不以写入时发现新字符串改变文件大小。

### 7.3 对齐与填充

普通数据／元数据填充为零；RX 的纯对齐空隙固定填 `0xCC`，不依赖宿主内存初值。N3 候选计算使用同一填充长度规则。局部字节选择是目标配置的一部分，不随线程数变化。

`SHF_MERGE/STRINGS` 不在输出上虚报合并：可在聚合输出节清除这些标志，原输入的所有内容和相对位置保持不变。重定位表达式不会受到字符串折叠影响。

## 8. AMD64 重定位规则

`S` 是本次定义的地址，`A` 是有符号 RELA addend，`P` 是补丁字段 VA；`GOT` 为 GOT 基址，`G` 为该符号槽相对 GOT 的偏移，`L` 为 canonical IPLT 地址。对 IFUNC 的普通地址需求，S 通过 canonical 规则取得；resolver 专用表达式例外。

| 输入族 | 表达式／处理 | 写入与范围 |
| --- | --- | --- |
| NONE | 无补丁、不形成需求 | 0 |
| 64 | S+A | 64 位模式；地址与宽算术单独检查 |
| 32／32S／16／8 | S+A | 对应零扩展／符号扩展／位宽策略，绝不静默截断 |
| PC64／PC32／PC16／PC8 | S+A-P | 对应有符号位宽 |
| PLT32 | 普通函数 S+A-P；IFUNC L+A-P | 有符号 32 位 |
| GOT32／GOT64 | G+A | 对应 GOT 相对槽偏移位宽 |
| GOTPCREL／GOTPCREL64／GOTPCRELX／REX_GOTPCRELX | GOT+G+A-P | 对应 PC 相对位宽，X 系列保留原指令 |
| GOTOFF64 | S+A-GOT | 64 位差值 |
| GOTPC32／GOTPC64 | GOT+A-P | 有符号对应位宽 |
| GOTPLT64／PLTOFF64 | 当前 small-model profile 不接受 | 输入错误，不分配模糊用途槽 |
| SIZE32／SIZE64 | 当前符号大小+A | SIZE32 使用 S32；SIZE64 写 64 位模式 |
| TPOFF32／TPOFF64 | 当前 TP offset+A | 有符号对应位宽 |
| GOTTPOFF | TpOffset 槽的地址+A-P | 有符号 32 位 |
| DTPOFF32／DTPOFF64 | 模板 offset+A；在已标记 LD→LE 组合内使用 TP offset | 对应 ABI 位宽 |
| TLSGD／TLSLD／GOTPC32_TLSDESC／TLSDESC_CALL | 已验证等长模板改写 | 由组合处理器独占补丁 |

具体表项还包含允许的符号类型、是否允许零弱引用、所需槽种类、表达式坐标和对齐。表外活动重定位明确拒绝。GOTPLT／PLTOFF 等大模型用法不在固定 small-model SDK 承诺内，明确拒绝，不能只见名称就套普通 GOT 表达式。

编码规则固定为：`U(n)` 检查 0 ≤ value < 2^n；`S(n)` 检查 -2^(n-1) ≤ value < 2^(n-1)；`SU(n)` 接受 S(n) 与 U(n) 的并集。R_8／R_16 用 SU，R_32 用 U，R_32S、PC8／16／32、GOT32、GOTPC32、GOTPCREL、DTPOFF32、SIZE32 用 S。GOTTPOFF／X 系列 PC 字段同为 S32。TLS TPOFF32 使用 S32。

64 位 ELF 字段按表达式的低 64 位编码，允许合法负 addend 的二补数表示；地址生成、文件范围和 128 位中间运算仍受检，不能以位模式规则掩盖非法地址或溢出。GOT32／SIZE32 的有符号检查与本次固定 LLD 目标实现一致；需要不同策略时须升级目标能力，不能让简表的“大小”字面含义决定检查规则。

`SHN_ABS` 不经过输入节映射，未定义弱值为零，COMMON 使用本次合成分配地址。对 TLS 符号使用非 TLS 地址表达式、对非 TLS 符号使用 TLS 表达式均拒绝。NOBITS 内没有可写文件补丁字段；指向 BSS 的地址引用正常允许。

本轮有意不做普通 GOTPCRELX→直接访问、跳转缩短等可选优化；合法 X relocation 保留 GOT 路径。TLS 必要等长重写是明确例外，不扩散成通用机器码优化器。

## 9. 补丁计划与写出归属

`Patch` 保存输出文件偏移、完整字节值、宽度、表达式来源及诊断位置；不是任意回调。普通重定位生成 1／2／4／8 字节 patch，TLS 组合生成完整等长替换区间，EH 处理器生成自己负责的结构字段。

补丁按 `(fileOffset,width,sourceOrder)` 排序，检测任何重叠。槽初始化、synthetic 表字段和输入重定位同样参加归属检查。相同位置即使碰巧值相同也不自动合并，避免隐藏重复处理。

写出分三类互斥区间：

1. `CopyExtent` 从当前快照复制的普通字节。
2. `GeneratedExtent` 头、表、synthetic 和确定性填充。
3. `PatchExtent` 覆盖前两类中明确预留的可修补字段。

复制／生成可以先完成，再应用已核验 patch；每个阶段内部切片不重叠。补丁覆盖是规划出的唯一例外，不允许两个写线程同时持有同一目标区间。输入快照始终不变。

符号表顺序为 null、输出节局部符号、保留输入局部符号、全局符号；局部在前、`sh_info` 指向首个全局。全局名采用稳定字节序排序，TLS 值、绝对值、丢弃符号和原始 size 分别按规则输出。超大节编号用扩展节计数及 SYMTAB_SHNDX，不截断为 16 位。

`.note.gnu.property`：合并 SDK 所需 ISA 需求并验证请求能力；不因为个别输入带 CET 标记就宣称整个镜像有 IBT／SHSTK。本目标默认不发布 CET 保证，合成 stub 不需要冒充 CET 兼容。若以后提供该能力，需同时升级 stub 模板、属性归并与目标能力，不能仅复制 note。

## 10. 输出事务与独立检查

`OutputPublisher` 在目标目录创建随机私有文件，验证与输入、SDK、profile、缓存主文件均无别名冲突。先确定最终大小并清零，受检复制／生成，再写 patch；写出器不求地址、不选符号。

独立 `ImageInspector` 重新解析已写出的 ELF 头、程序头和节头，确认类型／目标、范围、同余、权限、NOBITS、TLS／EH 覆盖、入口落入 X LOAD，以及不存在解释器和动态段。它与 ImagePlan 比较结构，不复用 writer 的宿主 struct 内存当作“重新读取”。

文件完成后计算 SHA-256，设置 0755，并执行文件同步；原子改名是主产物提交点。文件同步／改名前的任何错误保留旧文件。改名后若目录同步失败，报告已发布但持久化状态不确定的警告，不能声称旧文件仍在，也不返回一个假装未发布的可重试状态。

可执行文件、证书和 map 不组成多文件原子事务。主产物成功后再独立原子保存辅助文件；失败仅影响辅助状态。清理只删除本会话创建的私有临时路径，不扫描或清除用户目录中的任意同名文件。
