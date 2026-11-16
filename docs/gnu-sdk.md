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
