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

、N2、N3 搜索及 LLD 适配仍待后续模块。

| N3 启动 profile 解码与当前输入绑定 | 完成 | 实际对象摘要／节形状、访问范围和 RX／R 类别拒绝检查 |
