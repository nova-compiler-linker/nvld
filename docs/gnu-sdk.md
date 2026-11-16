# 从显式 GNU sysroot 物化 SDK

`nvld-sdk-bind TEMPLATE.json SDK.json [SYSROOT]` 保留原有显式文件绑定用法；给出第三个参数时，将模板的文件路径解释为 sysroot 内的 GNU 路径，并在准备阶段展开静态归档脚本。生产 `nvld` 仍不读取链接脚本、不查找本机库、不隐式查询编译器或下载依赖。

```sh
nvld-sdk-bind sdk-template.json sdk.json /absolute/linux-sysroot
```

模板沿用 SDK schema；CRT／libraries 文件条目的 digest 可省略，输出绑定当前实际文件。绝对 `/usr/lib/...` 路径从 SYSROOT 重定位，顶层相对路径从 SYSROOT 解析，脚本内部相对路径从脚本目录解析，`=/usr/lib/...` 同样表示显式 sysroot。`..` 或 symlink 解析后逃出 sysroot 会拒绝。Runtime 等自建库应先放进同一受控 sysroot，再由模板指向；不回退宿主安装。

导入器接受普通 GNU archive 或以下受限脚本：可选 `OUTPUT_FORMAT(elf64-x86-64)`，随后单个 `INPUT(...)` 或 `GROUP(...)`，其中可嵌套 `AS_NEEDED(...)`；静态归档的 AS_NEEDED 不增加动态装载语义。支持注释、引号路径和逗号分隔。拒绝 SEARCH_DIR、`-l` 搜索、通配符、SECTIONS、共享对象及其他通用脚本命令。脚本递归、路径数、大小和环有界。

INPUT 保留顺序和内部 group；GROUP 合并内部归档为一个显式组。相同归档的有序重复出现保留。输出只含真实归档和 CRT 的绝对路径及摘要，provider archive 也须指向展开后的真实归档。导入与绑定两次读取的文件摘要不同会拒绝，不生成混合快照。输出和全部源脚本、CRT、归档及模板检查物理／路径别名，复读后原子发布。

固定 GNU SDK 还必须明确写出运行时需要的弱节边界。例如当前 glibc 闭包中的 `__start___libc_IO_vtables`／`__stop___libc_IO_vtables` 对应 `__libc_IO_vtables`，`__start___libc_atexit`／`__stop___libc_atexit` 对应 `__libc_atexit`，分别使用 start／end 配方。弱未定义能通过普通解析不代表这些运行时边界可以留零。该配方由固定 SDK 提供，不能通过假定整个 libc 已运行验证来省略。

本机已将 Debian bookworm 的 CRT、GCC 静态支持、libstdc++、libm 和 libc 物化到忽略的 build 目录，使用真实 C++ vector／sin／printf 闭包交叉生成 ELF，并检查 N1 和 N2。依赖版本和文件摘要属于这次具体材料，不是对所有 GNU SDK 的支持承诺；Linux 执行仍需目标运行器。

## 可复现的真实 Runtime／C++ 闭包检查

准备好固定 sysroot 和真实 NVC Runtime 源码后运行：

```sh
python3 tools/check-gnu-runtime.py \
  --sysroot /path/debian12-sysroot --nvc-root /path/nvc \
  --cxx /path/clang++ --ar /path/llvm-ar --nm /path/llvm-nm \
  --nvld-bin build/debug --work-dir build/real-runtime-check
```

work-dir 必须为空，保留全部源、对象、描述符、请求、trace、map 和产物供复读；不删除用户已有目录、不下载依赖。检查编译真实 Runtime.cpp、从共享头生成并核对 Runtime 契约，构建显式 C++ math 的 abs／sin／cos／sqrt／PI／E 包和调用方，完成 SDK／对象绑定，再比较 N1 off、N2 hit、N3 小预算排序以及当前 ABI 失配保留旧产物。记录针对已生成机器码的明确 ABI fixture；不声称 NVC 已生成语言层 uni／完整语义记录。

Linux x86-64 自动执行并核对 Runtime 输出及退出码；其他宿主可显式给出 `--runner`，否则标记未执行。结果属于功能正确性材料，不是正式 benchmark 或启动收益结论。本轮结果见[真实闭包记录](evidence/gnu-runtime-checks-2026-11-16.json)。
