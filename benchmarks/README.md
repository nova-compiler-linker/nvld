# NVLD Benchmark 基础设施

本目录只提供**可复现的测量工具和数据格式**，不包含性能结论。任何对外数字都应连同机器、负载、工具版本、输入规模、线程数和原始样本一起报告；没有对照和正确性检查的“加速比”不进入结论。

## 1. 构建

Benchmark 需要测试辅助程序（`nvld-session-tests emit`）和 N1 微型基准：

```sh
cmake --preset clang-bench
cmake --build --preset clang-bench --parallel
ctest --preset clang-bench
```

需要 Linux x86-64（生成并执行 ELF）、`clang`、`llvm-ar`、`llvm-nm`、`ld.lld`、Python 3。macOS 可以生成 ELF 并做结构检查，但不能执行生成的 Linux 程序；脚本会跳过执行并标记 `not run on this host`。

## 2. 快速运行

```sh
# 2k sections / 100 members，2 次采样；适合冒烟
python3 benchmarks/run.py quick

# 20k / 200，5 次采样，N1 + N2 + N3 + LLD 参考
python3 benchmarks/run.py all

# 只跑链接；可用 --sections / --members / --iterations / --threads 覆盖
python3 benchmarks/run.py link --sections 20000 --members 200 --iterations 5

# 只跑 N1 布局 microbenchmark
python3 benchmarks/run.py n1 --n1-items 10000000 --n1-threads 16

# 只收集体积基线
python3 benchmarks/run.py size --build-dir build/release \
  --artifact program --cache-dir cache --map map.json
```

结果写到 `results/<UTC 时间戳>/`：

```text
results/<timestamp>/
  metadata.json          机器、源码提交、工具路径、脏工作区状态
  SUMMARY.md             本次运行的索引，不含未经验证的结论
  link/
    link-results.json    每个模式的原始样本、中位数、阶段时间、峰值 RSS
    link-summary.md      便于人工查看的表格
    trace-*.json         NVLD 自身阶段和 N1/N2/N3 统计
  n1.json                N1 布局 microbenchmark
  size/
    size.json            二进制、ELF、缓存、map 的字节和结构
    size-summary.md
```

`results/` 默认被 `.gitignore` 忽略；需要归档时显式复制到 `docs/evidence/` 或发布包。

## 3. 测量口径

### 3.1 正确性优先

- 每次计时前先核对 NVLD 产物与基线逐字节一致（N1/N2）；N3 改变布局，检查执行退出码、权限和合法性，不要求字节一致。
- 生成的静态 ELF 在 Linux x86-64 上实际执行，基准退出码必须为 42；NVC e2e 的 trap 用例另按 134 和 `NOVA-R-` 检查。
- `ld.lld` 只作工程量级参考：它不做 Nova ABI、SDK 快照和 Runtime 校验，不能把 NVLD/LLD 倍数写成公平加速比。

### 3.2 N1

- 必须同时报告 `off` / `on` / `auto`，以及单线程和多线程。
- 报告实际扫描的 section 数、layout 阶段时间、端到端时间、峰值 RSS 和产物字节一致。
- 先看 `benchmarks/n1_bench.cpp` 的纯布局结果，再看完整链接；纯布局加速不能自动写成端到端收益。
- 小任务会走串行路径（`TaskExecutor` 的阈值），报告要说明线程数和任务数。

### 3.3 N2

- cold 与 fast-hit 分开；默认 lean certificate，`N2_FULL=1` 跑完整证书。
- 记录证书字节、fast sidecar 字节、checked-reads、resolve 时间、命中状态和失效原因。
- fast path 失败时必须回退完整证书；`NVLD_CERT_NO_FAST=1` 可强制关闭 fast path。
- 大负载（100k）如果证书编码失败，必须记录 `NOVA-L-RESOURCE` 和 `cacheStatus=miss/absent`，不能把“没有缓存”写成“缓存慢”。

### 3.4 N3

- 记录 baseline 与 joint 的 J、pages、order 阶段时间、map 字节、候选数、接受数和 `improved`。
- `accepted=0` 不等于没有改善：hot-first seed 是直接加入的基线改进，不占候选接受计数。
- N3 是 build-time/offline 机制；端到端时间必须与 baseline 同表报告，不能只报 J。
- 真实启动行为（缺页、启动时间）目前仍是后续工作；现有数据只证明布局目标和执行正确性。

### 3.5 LLD 参考

- 可以用 `--lld /path/to/ld.lld` 记录同一份 ELF 输入的链接时间，但必须标注“不做 Nova 校验”。
- 原版 LLD 与改造版 LLD 的对照属于适配器实验，使用 `adapters/lld/` 和 `tests/lld/` 的固定源码/补丁流程；不要把不同 LLD 构建的结果混进 NVLD 主表。
- `benchmarks/lld_n1.py` 对同一份合成对象测量原版 LLD、补丁 off/on/auto 的中位数、标准差、扫描 section 数和字节一致性：

```sh
python3 benchmarks/lld_n1.py \
  --clang /path/to/clang \
  --baseline-lld /path/to/baseline/ld.lld \
  --modified-lld /path/to/modified/ld.lld \
  --output results/lld-n1
```

这组数据只回答“LLD 内 N1 适配路径的布局成本”，不能和 NVLD 链接时间拼成一张表。

## 4. 环境与统计

`metadata.json` 自动记录：

- 主机平台、架构、CPU 数；
- 源码提交和 `git status --porcelain`（脏工作区会让数字不可复现）；
- `nvld`、`clang`、`llvm-ar`、`ld.lld` 路径；
- 输出目录和运行模式。

`link.py` 还记录：

- 每个模式的全部样本、中位数、最小值、最大值、标准差；
- 通过 `/usr/bin/time -f %M` 取得的峰值 RSS（若可用）；
- trace 中的 `resolve`、`layout`、N1/N2/N3 统计和产物摘要；
- 基线产物的 SHA-256、大小和实际退出码。

正式对外数字应满足：

- 空载或固定负载、固定 CPU（`taskset`）、固定频率策略；
- 至少 5 次采样（快速冒烟除外），先预热；
- 同一轮内比较，不跨机器拼接绝对值；
- 报告原始样本，不只报中位数。

## 5. 体积基线

`benchmarks/size.py` 记录：

- 六个发行二进制的原始字节、gzip 字节、strip 后字节、动态依赖；
- 生成 ELF 的字节、`size` 的 text/data/bss、`readelf -l` 的 LOAD `filesz/memsz`、strip/gzip 字节；
- N2 缓存总字节、`current.cert`、`current.fast`；
- N3 map 字节。

脚本只收集数据，不设定体积门限。门限和回归比较应在 CI 中另行加入，并保留历史基线。

## 6. CI 冒烟

`.github/workflows/ci.yml` 的 `benchmark-smoke` 任务只验证：

- benchmark 脚本能构建并运行；
- 小规模 fixture 能生成、链接、执行；
- 结果 JSON/Markdown 结构完整。

它不比较性能，也不把冒烟结果当正式 benchmark。正式结果在目标 Linux 机器上按第 2 节命令运行，原始数据归档到发布包或 `docs/evidence/`。

`benchmarks/gate.py` 可做结构/字节一致性门禁；提供 `--baseline` 时按 `--max-regression` 检查每个非 LLD run 的中位数回退：

```sh
python3 benchmarks/gate.py --results results/<timestamp> \
  --baseline results/<previous>/link-results.json \
  --max-regression 0.10
```

没有 baseline 时只检查 schema、样本、中位数和 N1/N2 字节一致性；这不是性能门禁，不能把“gate 通过”写成“性能没有回退”。

## 7. 未完成

- 真实应用负载、编辑轨迹和启动 profile 的采集；
- N2 的 COMDAT／归档组／候选变化矩阵；
- N3 的实际缺页／启动时间与 LLD 试链接成本；
- 100k 以上证书/map 的流式处理；
- 性能门限、趋势图和 CI 回归比较。

这些缺口不代表当前脚本不能跑；它们决定哪些结论可以对外说，详见 [Benchmark 汇总](../docs/benchmark-report-2026-12-10.md)。
