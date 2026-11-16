# LLD N2：保守 lazy 闭包证书

`closure.py` 是 LLD 的外部接入路径，不改变 LLD 原生 lazy 解析规则，也不把 NVLD 的有序归档规则套入 LLD。它以完整 lazy 控制形状作为保守见证：显式对象及所有归档成员的 ELF 头、节头、符号／字符串表、重定位、组、notes／EH 和归档目录逐字节绑定，只有普通分配 PROGBITS 内容被掩去。相同大小的机器码或数据编辑可以命中；符号、位置／大小、归档候选或目录变化会失效。对象数量和 shape 解码成本仍然存在，不预设更快。

```sh
python3 adapters/lld/n2/closure.py --lld /path/ld.lld \
  --manifest inputs.json --output program \
  --certificate resolution.cert --report resolution.json
```

manifest 为 `{"schema":1,"inputs":[{"path":"main.o","digest":"sha256:..."},{"path":"lib.a","digest":"sha256:..."}],"undefined":[]}`；路径相对 manifest，`undefined` 可省略。可选 `--entry` 默认 `_start`，模式为 read-only／read-write／refresh。全部输入先按外部摘要核验并复制为私有快照，不会在链接中跟随源文件更新。

首次完整 LLD 链接通过 `--trace` 取得实际对象激活顺序，不自行选择成员。随后将这些当前对象交给同一 LLD 做一次闭包链接；只有产物逐字节相同才保存证书。闭包无法表达原生结果时标记 not-applicable，发布原生结果。此额外链接属于 cache miss 成本，不能省略报告。

命中前核验环境身份、全部当前 lazy 控制形状、成员身份、显式对象完整性、证书完整性和此前原生／闭包相等记录。之后仅把已验证的当前对象交给 LLD，不再让它遍历原归档选择候选；地址、机器码、重定位、TLS、EH 和输出全部由本次 LLD 重新处理。相同输入时还要求新闭包摘要与保存的相等记录一致；闭包失败或不一致会回到完整路径。`--verify-hit` 另做一次完整原生链接用于正确性审计，报告明确列出这次额外工作；性能运行应关闭它。

这是完整 lazy 控制形状的保守外部模式，和 NVLD 的细粒度正负查询证书有不同成本及失效粒度。设计中的 LLD 内部 observer／细粒度决定回放仍是单独的未完成路径，不能把本工具称为该内部补丁。跨布局的旧地址和旧产物块均不复用。

当前接纳显式 AMD64 ELF64 LE 对象和普通 GNU 归档；扩展节表、重复成员名、dependent libraries、版本化符号、脚本与 LTO 不进入缓存覆盖。普通链接仍可走原生完整路径。固定关闭 GC、ICF、relax、build-id；不暴露任意附加参数。只有已证明可闭包重放的输入才报告 hit。

证书使用 `LLDCERT1`、u64 payload 长度、SHA-256 和规范 JSON，设 64 MiB 上限。输出／证书／报告互相及对输入／manifest／链接器检查别名。主 ELF 复读后原子发布，再尽力保存证书及报告；辅助错误不会撤销主产物。报告区分 shape／链接开销、实际链接次数、失效原因和未送进 LLD 的 lazy 对象数，不将它当作跳过所有解析开销。

检查覆盖首次 miss／再次 hit、同大小函数体编辑后仍用当前字节、前置归档新增提供者、证书损坏／不完整计划、refresh／read-only、显式原生审计、硬链接和当前未定义失败保留旧产物。固定 LLD 24 与 LLD 18 均运行了这组检查；真实 SDK 负载及性能结论仍待单独验收。
