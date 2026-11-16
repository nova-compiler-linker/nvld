# LLD 实验适配

固定上游提交为 `8345985565b9c9eb8bc9199eac2242dc5af1acbc`。文件摘要见 [source-pin.json](source-pin.json)，主体参考记录见 [LLD 设计依据](../../docs/architecture/lld-reference.md)。

N1 已提供独立桥接库与固定源码补丁。桥接库复用 NVLD 的精确扫描，测试覆盖绝对 dot 到 outSecOff 的换算、跨线程／块长等价，以及失败时不写任何 LLD 字段。补丁已在固定原始源码上通过 `git apply --check`。**当前尚未完成整套改造 LLD 的编译和 ELF／性能对照；N2 的 LLD 接入仍待实现。N3 已有[外部试链接适配](n3/README.md)，当前覆盖显式对象和唯一全节 anchor；完整负载与固定现代 LLD 实验仍待完成。**

在固定 LLVM checkout 中应用预生成补丁，或重新生成：

```sh
python3 /path/nvld/adapters/lld/make-n1-patch.py \
  --llvm-root /path/llvm-project --output /tmp/n1.patch
cd /path/llvm-project
git apply --check /tmp/n1.patch
git apply /tmp/n1.patch
```

生成器只读 checkout，拒绝不匹配的源文件。构建 LLD 时另传 `-DNVLD_N1_ROOT=/path/nvld`。桥接库只依赖 C++17、线程运行库和 NVLD 的 N1／TaskExecutor，不链接 NVLD ELF 核心。LLVM 的异常禁用策略不扩散到扫描实现内部。

实验环境变量：

| 变量 | 值／默认 |
| --- | --- |
| `NVLD_LLD_N1` | `off`（默认）／`on`／`auto` |
| `NVLD_LLD_N1_BLOCK` | 块长，默认 4096 |
| `NVLD_LLD_N1_MIN` | auto 阈值，默认 16384 |
| `NVLD_LLD_N1_TRACE` | `1` 时将逐 run 的 `NVLD_N1` JSON 行写 stderr |

接入仅覆盖无 SECTIONS 脚本、静态 AMD64 ELF64 LE 的普通分配节 run。TLS、LINK_ORDER、merge、compressed、spill、EH 和 synthetic 形成 barrier。每轮重新读取大小和对齐；成功后统一提交 outSecOff、dot 和该 run 的输出节增长。外围符号命令、RELRO padding、LMA 与段逻辑继续由原 LLD 路径处理。auto 未达阈值或范围／资源无法处理时，保持原字段并执行原循环。

正确性与性能验收须记录 LLVM 和 NVLD 两个源码身份、构建选项及 N1 覆盖。分别比较原始 LLD、补丁 off 和补丁 on；性能运行关闭 trace，覆盖运行另开 trace。不能把桥接单测或可应用补丁视为双系统验收。
