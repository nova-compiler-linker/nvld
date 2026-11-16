# LLD N3 外部布局适配

`order.py` 用实际 LLD 试链接提供布局；`nvld-lld-order-search` 使用与 NVLD 相同的纯 `searchOrders` 和受检 128 位页成本函数。每次候选的试链接开销纳入报告，不能和 NVLD 内部试探布局的成本混为一谈。

```sh
python3 adapters/lld/n3/order.py \
  --lld /path/to/ld.lld --search build/debug/nvld-lld-order-search \
  --manifest experiment.json --output program --report layout.json
```

默认同时生成 `layout.order`，也可用 `--order-file` 指定。主 ELF 经过回读检查后原子发布；排序文件或报告写入失败会报告 warning，保留已发布 ELF。输入、manifest 和三个输出之间检查路径／硬链接别名。生产 NVLD 不调用此工具。

manifest schema 1 示例：

```json
{
  "schema": 1,
  "inputs": [{"path":"app.o", "digest":"sha256:<current ELF digest>"}],
  "phases": [{
    "id":"startup", "weight":1, "page-budget":4,
    "accesses":[
      {"symbol":"hot_function", "offset":0, "length":128, "kind":"code"},
      {"symbol":"hot_constant", "offset":0, "length":64, "kind":"readonly"}
    ]
  }],
  "candidate-budget":64,
  "lambda":1,
  "mu":0,
  "max-growth-bytes":65536
}
```

输入路径相对 manifest；摘要先核验，再复制为私有快照，全部试链接使用这些副本。访问 symbol 是对应输入节的唯一全局 anchor，offset 相对该节。phase 数值为 JSON 安全非负整数，weight 必须为正；重复键、错误权限、越界访问和失配摘要拒绝。

当前覆盖有明确边界：显式 AMD64 ELF64 LE 对象；普通 `.text[.*]` 和 `.rodata[.*]`，每个非空 RX／R 节具有一个从偏移零覆盖全节的唯一强全局符号；普通 `.data[.*]`／`.bss[.*]` 由 LLD 保持原样。不覆盖归档、COMDAT、弱定义／GNU_UNIQUE／IFUNC、TLS、EH、特殊分配节和具有局部符号歧义的节。输入无法表示为该排序空间时拒绝，不能把热符号子集当作完整 domain。

工具先回读自然 LLD 布局，再写完整 ordering file，要求它逐字节复现自然基线。domain 来自实际输出节；候选顺序必须与回读后的顺序完全一致，节大小／对齐／权限／不重叠范围也须成立。链接固定关闭 GC、ICF、relax 和 build-id，不接受脚本及额外排序参数。范围不可满足或超增长上限的候选计为 rejected。最后再次链接胜出顺序，核对每阶段页数、增长和三个成本分量。

报告保存输入摘要、LLD／搜索程序二进制摘要、LLD version、固定参数、输入节单位、最终实际地址、ordering symbols、baseline／independent／final 成本、候选数和全部试链接耗时。LLD 版本由调用方明确选择；当前本机正确性检查使用 LLD 18，不构成固定现代 LLD 源码的最终研究验收。

本机集成检查用真实汇编、LLD 和共享搜索程序生成 ELF，检查热代码／R 页数都减少、跨次产物相同，以及摘要／权限／不完整 anchor／硬链接拒绝保留旧产物。Linux x86-64 时额外执行退出码 42；macOS 只检查交叉生成结果。
