# 真实 NVC 与 NVLD 联合检查

NVC 已修复导入声明的模块归属，并能从真实 Typed AST／lowering ABI 生成独立模块的语义声明。LLVM 18 后端写出目标文件，`nvld-object-bind` 绑定严格 `.nova.abi`，`nvld-compiler-link` 进入同一自研会话；生产流程不调用 LLD。NVC 的 `--emit=exe` 已接通该流程，工具／SDK／Runtime 接口路径全部显式给出。

NVC 中的 `nova/Std/Math.def` 同时驱动前端声明、真实 C++ math 包装和对象记录。函数支持 int／float abs、fabs、sin、cos、sqrt、floor、ceil、pow，常量为只读 PI／E。int abs 的溢出调用真实 Runtime trap。内建 uni 的输出、输入、async 与 trap 通过既有 lowering 绑定真实 Runtime；不是测试 Runtime 替身。

先按 [GNU SDK 物化](gnu-sdk.md) 准备固定 sysroot，并运行 `tools/check-gnu-runtime.py` 生成实际 Runtime 归档、共享接口和绑定 SDK。然后在 NVLD 根目录运行：

```sh
python3 tools/check-nvc-toolchain.py \
  --nvc /nvc/build/nvc --nvc-root /nvc \
  --backend /tools/nova-llvm-backend --nvld-bin /nvld/build/release \
  --sdk /check/sdk.json --runtime-interface /check/runtime-interface.json \
  --sysroot /sdk/sysroot --gcc-version 12 --cxx /tools/clang++ \
  --work-dir /check/new-nvc-check
```

工具不下载依赖。检查真实多模块类构造／虚调用、math、async main、uni input／println 和整数 trap，各自比较未优化与优化后均能由 NVLD 生成独立可复读 ELF。对当前调用方与提供者制造 ABI 冲突时，严格拒绝并保留旧产物。

稳定对象路径和 NVC `--build-directory` 两种调用均检查 N2 命中、当前结果与完整链接字节一致。持久目录持有独占锁，模块在私有子目录全部编译／绑定后，先用 `--check-output` 验证完整 SDK 输入别名，再原子替换对象；真实检查覆盖误把稳定对象列为 SDK CRT 时，旧对象 inode／字节和旧主产物均保持。

本机记录见 [2026-11-17 联合检查](evidence/nvc-toolchain-checks-2026-11-17.json)。宿主为 macOS arm64，Linux ELF **未执行**。工具在 Linux x86-64 会实际执行并检查状态／stdout／trap 诊断；其他宿主可用显式 `--runner` 参数数组前缀。当前证据只有结构、链接机制和失败保留结论，不构成目标行为或性能结论。输入程序的期望状态记录不等于已观察状态。

这不实现包获取／版本解算、三平台发行、CI/CD、正式 benchmark 或体积优化；当前交付状态、发行流程和 benchmark 基础设施见 [README](../README.md)、[发布说明](releasing.md) 和 [Benchmark 汇总](benchmark-report-2026-12-10.md)。
