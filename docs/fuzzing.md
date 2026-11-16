# 解析器与解析回放模糊检查

Clang libFuzzer 入口分别覆盖 ELF 对象、GNU 归档、JSON／请求／SDK／Nova 帧／证书／编译器声明／GNU 归档脚本、已写镜像、原始 EH 记录和对齐扫描的顺序等价。对象与归档在成功完整解析并生成证书时，还检查当前输入的回放与完整解析绑定相同。所有路径只处理提供的字节，不从被模糊的请求读取文件。

```sh
cmake --preset clang-fuzz
cmake --build --preset clang-fuzz --parallel
python3 tools/make-fuzz-corpus.py \
  --clang /path/clang --ar /path/llvm-ar --lld /path/ld.lld \
  --output build/fuzz-corpus
build/fuzz/nvld-fuzz-object -runs=2000 -max_len=65536 build/fuzz-corpus/object
```

其他入口为 `archive`、`protocol`、`image` 、`eh` 和 `alignment`，对应同名 corpus 子目录。构建要求 `NVLD_SANITIZE=ON`，使 core 也受到 ASan／UBSan 和 coverage instrumentation 检查。解析器输入限制为 64 KiB，对齐入口限制为 256 字节；对象数量与元数据数量另有 harness 上限，避免把超时资源耗尽当成解析 bug。

本机 Clang 23 的 coverage 对象曾被 Apple ld 以 `invalid r_symbolnum` 拒绝；本次用 LLVM 的 Mach-O 链接器构建成功。遇到同样问题可显式配置工具链路径：

```sh
cmake --preset clang-fuzz \
  -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=/path/to/ld64.lld
```

seed 工具使用明确给出的 LLVM 工具生成对象、归档和静态 ELF，再生成协议／ABI／EH 样本；不下载 SDK。生成结果和发现的样本放在忽略的 build 目录。崩溃复现样本应最小化后转成有明确预期的回归测试。

当前六个入口各运行 2,000 次，未出现 sanitizer、扫描等价或回放一致性报告，机器、源码与二进制身份记录在[本轮有界检查记录](evidence/fuzz-final-smoke-2026-11-16.json)。较早五入口结果保留在[历史记录](evidence/fuzz-smoke-2026-11-16.json)。这属于短程 smoke，不是长期覆盖率结论、Linux 执行验收或性能实验。

新增声明物化、精确 JSON 编码大小与直接相等比较、GNU 脚本解析的有界检查见 [2026-11-17 记录](evidence/fuzz-checks-2026-11-17.json)。六入口各 2,000 次通过；原始输入不触发外部文件读取。
