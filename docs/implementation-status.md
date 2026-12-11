# 实现记录

按模块完成检查后独立提交，尚未完成的功能不声明为能力。

| 模块 | 状态 | 检查 |
| --- | --- | --- |
| 构建与 support primitives | 完成 | Debug 构建；范围／LEB／UTF-8／SHA-256 标准向量与流式测试 |
| JSON／JCS／SemVer | 完成 | 严格重复键、UTF-16 排序、Unicode／数值／资源拒绝、版本排序测试 |
| 文件事务／任务执行／摘要帧 | 完成 | 原子替换与失败保留、硬链接身份、帧损坏、任务错误排序与取消测试 |
| 请求／SDK 规范化 | 完成 | schema／路径／角色／能力／目标／版本／边界配方与 SDK 摘要绑定测试 |
| 不可变输入快照／输入图 | 完成 | 摘要／预算／硬链接／失败保留与重复归档 occurrence 测试 |
| ELF64 对象读取 | 完成 | 真实跨目标 C++／TLS／COMDAT 对象；扩展头、损坏符号／重定位／组索引和 NOBITS 测试 |
| GNU／SysV 归档读取 | 完成 | 真实 ar、奇偶长名填充、64 位索引、重复候选与损坏偏移测试 |
| 符号状态机／因果图 | 完成 | 强弱／COMMON／TLS／合成冲突、稳定驻留、observer 与解释链测试 |
| EH 记录解码／组关联 | 完成 | DWARF32／64、真实 C++ personality／LSDA、FDE 存活和损坏记录测试 |
| AMD64 重定位规则／求值 | 完成 | PC／GOT／TLS／位宽边界与未知类型拒绝测试 |
| TLS 等长规范化 | 完成 | 真实 GD／LD 直接与间接调用、GNU2 descriptor、损坏模板与失活节测试 |
| 有序归档解析与对象激活 | 完成 | 真实 ELF 的反向依赖／组闭包／弱引用／COMMON 覆盖／COMDAT 丢弃／过期候选／TLS 需求测试 |
| Nova ABI 帧／实体／契约解码 | 完成 | JCS 摘要、实体归属、函数签名、冻结布局差异与损坏帧测试 |
| Nova ABI 提供者／入口验证 | 完成 | 真实 ELF 与 ABI 帧的提供者归属、布局无重定位依赖、契约差异、缺失导出和 C main adapter 检查 |
| N1 精确对齐扫描算法 | 完成 | 随机节序列跨块长与顺序等价、20k 组合律检查、并行回填与相同溢出错误 |
| 地址映射／补丁与写出归属 | 完成 | 仿射负 addend、重写区间洞、NOBITS、端点、补丁重叠及写出完整覆盖检查 |
| 节分类／初始化顺序／GNU notes | 完成 | 权限与特殊类型拒绝、数组优先级、GNU ABI baseline、build-id 剥离及 ISA／CET 属性政策检查 |
| 资源冻结／GOT／IFUNC／COMMON／EH 配方 | 完成 | 真实组合对象的槽去重、IFUNC 三类资源、TLS 改写消费、数组顺序及保留 EH 记录检查 |
| LOAD／TLS／RELRO 布局与 N1 接入 | 完成 | 真实组合对象跨扫描模式地址等价、段同余／权限、TLS block 与固定 chunk 约束检查 |
| 当前符号求值／静态符号表／目标边界 | 完成 | TLS value 与 TP offset、IFUNC resolver／canonical 分离、COMMON 当前地址及有序 ELF 符号编码检查 |
| 重定位／TLS／IFUNC／EH 补丁计划 | 完成 | 组合对象生成无重叠补丁、GOT 与 canonical stub、FDE CIE 引用和 EH 搜索表重建检查 |
| 独立 ELF 复读检查器 | 完成 | LLD 参考静态 ELF、损坏入口／W+X LOAD／表偏移／截断，以及符号表、TLS 和段覆盖检查 |
| ELF 写出／事务发布 | 完成 | 完整组合 ELF 的独立复读、N1 产物逐字节相同、Python 独立校核 IFUNC／EH／TLS、复读摘要及输入别名拒绝检查 |
| N3 启动 profile 解码与当前输入绑定 | 完成 | 实际对象摘要／节形状、访问范围和 RX／R 类别拒绝检查 |
| N3 精确成本／确定性联合搜索 | 完成 | 完整 trial 布局与范围约束、严格改善、跨线程确定性、预算上限、N1 正式布局重算及非线性耦合反例检查 |
| N2 解析 shape／环境键 | 完成 | 地址／普通函数体变化可复用、定义强弱变化失效、COMMON 覆盖域与规范 u64 编码检查 |
| N2 事件采集／证书帧与结构校验 | 完成 | 真实归档正向与负向查询、稳定对象身份、事件连续性、损坏帧和未覆盖语义拒绝检查 |
| N2 见证验证／成员决定回放 | 完成 | 当前机器码／重定位位置变化命中且产物等于完整解析；前置新候选、跳过候选资格变化、构建身份变化失效；弱未定义回放检查 |
| N2 缓存快照／原子保存与别名保护 | 完成 | miss／损坏分类、确定路径、完整帧替换、输入／主产物 hard-link 别名拒绝检查 |
| 链接 map／因果解释／阶段观测与辅助事务 | 完成 | 当前对象与 chunk 映射、IFUNC 双地址、符号解释链、trace 计时及辅助文件输入／主产物别名拒绝检查 |
| LinkSession 生产请求到发布链路 | 完成 | 真实 Nova ABI 与 SDK 清单、N1 字节等价、N2 命中后仍拒绝当前 ABI 改变、N3 正式重算、取消／预算／辅助失败保留主产物检查 |
| 生产 CLI／机器协议 | 完成 | capabilities、一次 JSON 响应、request-id 保留、选项拒绝、真实请求到 ELF 与缓存命中报告检查 |
| N2 COMMON／COMDAT／组闭包／TLS 与关联节 | 完成 | COMMON 合并和归档覆盖、COMDAT 及 LINK_ORDER 丢弃、反向组闭包、TLSGD 回放均与完整产物逐字节相同；策略与 shape 升为 v2 |
| 并行对象／归档目录准备与候选复用 | 完成 | 显式对象及目录并行准备、物理身份去重、成员按需解码复用、取消检查；N2 不能绕过无查询归档的格式验证 |
| 启动样本到 N3 profile 的交接工具 | 完成 | 镜像摘要绑定、地址区间反解、RX／R 检查、未知地址覆盖率、合并区间与 CLI 导入后再次链接检查 |
| 固定 SDK 需求盘点工具 | 完成 | CRT／归档摘要、成员级需求、可选 map 身份绑定；未选不支持成员的完整链接可成功，盘点单独指出该成员 |
| SDK 清单摘要绑定与路径交接 | 完成 | 显式文件清单的 ELF／归档格式、当前摘要与 Nova 实体绑定、异目录输出绝对路径、输出复读及模板别名拒绝；绑定后 CLI 可链接 |
| 可嵌入 I/O provider 与内存文件事务 | 完成 | 自定义输入逐字节摘要复核、内存别名／失败保留／发布状态；完整 Nova 请求在内存中生成与文件系统版本相同的 ELF |
| LLD N1 桥接与固定源码补丁 | 完整构建检查通过（见后续记录） | 随机绝对 dot／outSecOff 等价、提交前检查与失败不写字段；固定源码补丁通过 git apply --check |
| Nova 物理签名与结构契约形状 | 完成 | 物理参数／返回属性、重复属性、空／NUL 类型、基类身份与 vptr／header 对齐拒绝检查 |
| 归档需求工作集与准备 shape 复用 | 完成 | 72 级归档链保持抽取与回放绑定，状态检查小于 1k；候选 shape／目录在单次调用复用，策略升为 v3 |
| 解析器与解析回放模糊入口 | 完成（有界 smoke） | ELF／归档／协议／镜像／EH 五个入口各 2,000 次，ASan／UBSan 无报告；可解析对象／归档检查完整解析与证书回放绑定一致 |
| 阶段内取消与发布提交点 | 完成 | 解析、N1／N3 和证书遍历检查取消；复读期间取消保留旧产物，提交后的异常仍返回已发布结果，超限请求保持退出码 7 |
| 独立算法构建层与纯页成本 | 完成 | N1 与 N3 整数目标独立于 ELF 构建；非线性耦合、128 位溢出及零权重检查，扫描新增 property fuzz 入口 |
| N3 纯候选搜索与布局适配 | 完成 | 固定项／domain／冷项顺序校验、共享预算、候选拒绝与取消；NVLD 继续用完整内部布局和补丁范围检查 |
| LLD N3 外部试链接与共享搜索 | 受限输入接入完成 | 真实 LLD 布局回读、自然基线字节复现、热 RX／R 触页改善、最终成本重算及失败保留；不构成完整 SDK／现代 LLD 验收 |
| 全构建回归与六类模糊检查 | 通过 | Debug／Release／ASan+UBSan 各 36 组；六个 fuzz 入口各 2,000 次，身份与范围见 evidence；未执行 Linux ELF |
| LLD N1 构建导出接入 | 完成 | 全源码 CMake 配置发现并修复 LLDTargets 对桥接库的导出依赖，改为嵌入 object；独立桥接检查仍通过 |
| ET_REL 元数据附加写出 | 完成 | 真实 C++ COMDAT／TLS／EH 对象的原数据、符号与 RELA 不变；元数据属性、预算、重复名称和扩展节计数／名称索引边界检查 |
| 后端对象 ABI 绑定与真实 ELF 提供者复核 | 完成 | 函数／storage 与入口绑定检查、幂等与不同旧记录拒绝、文件别名保护；CLI 完整链接测试改用先编译对象再附加记录 |
| 固定原版／改造版 LLD 全构建与 N1 对照 | 通过（本机结构检查） | 同源码和配置的完整 LLVM／LLD 24 构建，17k 节 off／on／auto、多块长／线程产物字节一致，SECTIONS 保持原路径 |
| LLD N2 保守外部闭包证书 | 完成（独立受限路径） | LLD 18／固定 LLD 24：同大小函数体编辑命中且等于当前原生 ELF，前置新提供者失效，损坏／不完整证书回退；不宣称内部细粒度补丁完成 |
| 大型 GNU 闭包证书预算与字节观测 | 完成 | 64 MiB 字节上限保持不变，codec 节点上限独立为 4m；真实 446 对象／440 归档成员生成约 20 MB 证书，再次命中且产物相同，报告实际保存大小 |
| 显式 sysroot 的 GNU SDK 脚本物化 | 完成 | GROUP／INPUT／AS_NEEDED、相对与 sysroot 路径、循环／逃逸／硬链接拒绝；真实 libm.a 展开后 C++／libm 闭包由 NVLD 写出 |
| 共享 Runtime C 声明的 SDK 实体生成 | 完成 | C++17 decltype 反射、bool／String SysV 展开、实际归档强函数集合复核、JCS 摘要与 SDK 接收；真实 Runtime 头反射 34 项 |
| GNU 无名 section-symbol COMDAT 签名 | 完成 | GCC libstdc++ `.stapsdt.base` 真实成员、无名已定义 STT_SECTION 与零符号拒绝；真实 Runtime／C++／glibc 完整闭包交叉写出通过，策略升为 v4 |
| 内存证书结构校验与 JSON 直接比较 | 完成 | 保留重复键／UTF-8／数值／深度／字节／节点预算；避免证书二次编码再解码，相关 11 组检查及真实 Runtime N2 命中通过 |
| 真实 GNU／Runtime／C++ math 可复现闭包 | 交叉生成检查通过 | 编译真实 Runtime、六个 math 实体及调用方，N1 off 字节相同、N2 命中、N3 正式布局与 ABI 拒绝保留；该轮未执行 Linux，后续 2026-12-10 首轮 benchmark 已在 Linux 执行同类产物 |
| 失败会话 trace 与提交前诊断 | 完成 | ABI 失败落盘原阶段／退出码／缓存状态／诊断，旧主产物保留；路径安全检查未完成时不写辅助文件，原失败码不被辅助错误覆盖 |
| 编译器语义声明到严格 ABI 帧 | 完成 | 显式 declarations 模式计算实体／契约与 base／slot 引用摘要；完整 schema／已有摘要拒绝保持，生成 ELF 与严格记录输入字节相同 |
| 共享 Runtime 接口核对编译器调用 | 完成 | 验证当前归档摘要与 Runtime 物理签名；歧义／缺失／冲突拒绝，严格 needs／uses 绑定 |
| 编译器显式链接与发布前路径检查 | 完成 | schema 1 组装、对象角色、SDK 完整快照及 CRT／归档硬链接保护；复用同一链接会话 |
| 真实 NVC 多模块、uni 与 C++ math 联合 | 交叉生成检查通过 | NVC 按模块生成真实记录，LLVM 18 目标文件，实际 Runtime／GNU SDK；10 个优化前后产物、稳定对象与源码驱动 N2 命中、当前 ABI 拒绝保留；该轮未执行 Linux，后续 NVC e2e 576 例已实际执行 |
| Linux x86-64 实机执行与首轮 benchmark | 完成（首轮） | 20k／100k／N3 基准产物实际执行并返回 42；N1 纯布局 1.38x–1.61x，完整链接无可测收益；N2 20k fast-hit 3.6x，100k 证书 absent；N3 J 873→2、pages 32→2；见 [Benchmark 汇总](benchmark-report-2026-12-10.md) |
| N2 fast sidecar 与证书回放 | 完成（20k 验证） | 完整证书 22.1 MB + `current.fast` 约 19 KB；命中 checked-reads 82,517→0；缺失／损坏／摘要不一致回退完整证书；100k 仍受 JSON 节点上限阻断 |
| N3 hot-first seed 与大 map | 完成（20k 验证） | 确定性 seed，J 873→2、code 14→1、readonly 18→1；order 约 417.9 ms；map 35.5 MB 落盘；N3 是离线／build-time 机制，不是在线链接加速 |
| NVC → LLVM 18 → NVLD 端到端执行 | 通过（外部 NVC） | 默认 192 例、扩展 576 例实际执行 0 失败；官方联调 10 个 ELF（modules/math/async/input/trap × plain/optimized）通过；源码压测 11,299 例 0 失败 |
| QEMU 交叉执行烟测 | 通过（2026-12-11） | macOS arm64 上用 qemu-system-x86_64 + Alpine virt kernel/static busybox 启动 NVLD 生成的静态 ELF，输出 `QEMU-LINUX: exit=42`；证据见 [qemu-smoke-2026-12-11.json](evidence/qemu-smoke-2026-12-11.json)；不是性能数据 |
| 发行、CI 与 benchmark 基础设施 | 完成（基础设施） | `GNUInstallDirs` 安装布局、确定性 `package-release.py`、`SOURCE_INFO`/校验和/可选签名、CI 与 tag 发布工作流、`benchmarks/run.py` 与 `size.py`；Windows 端口、实际三平台发行和体积数据仍待 |

固定 GNU／真实 Runtime／NVC 工具链已完成 Linux x86-64 首轮执行与性能测量：基准产物、NVC e2e 和官方联调均在目标机实际执行。首轮结果不是最终性能验收：N2 的 100k 证书、N3 的大规模 profile、真实应用／编辑轨迹、阶段时间、RSS／I/O 和体积基线仍需继续。LLD N2 外部证书不代表内部细粒度补丁已完成；LLD N3 外部路径仍有限制。

最新构建与源码统计见 [2026-11-17 检查记录](evidence/implementation-checks-2026-11-17.json)；[首轮记录](evidence/implementation-checks-2026-11-16.json) 保留历史范围。2026-12-10 的首轮 Linux 数据、口径和失败证据见 [Benchmark 汇总](benchmark-report-2026-12-10.md)。源码行数包含空行和注释，核心、测试、工具、适配分别计数，不能把总数视为核心代码量。
