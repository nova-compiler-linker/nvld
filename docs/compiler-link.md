# 编译器的显式链接入口

`nvld-compiler-link --sdk SDK.json --root-package demo --output app --application app.bound.o` 将显式路径和当前 SHA-256 转为现有 schema 1 请求，随后调用同一 `linkLoaded` 核心。它不调用系统链接器、不搜索库，也不从文件名推断角色。`--application`／`--package`／`--native` 可以按需要重复且保持顺序；CRT 与归档由 SDK 给定。

SDK 决定已声明的固定目标和 Runtime 要求，现有请求解析器再次验证所有字段。会话读取时仍核验当前输入摘要；准备请求和实际链接之间发生变化会被拒绝。所有 ELF、ABI、路径别名和原子发布检查与 `nvld --request` 相同。

可选 `--cache-directory DIR` 开启 N2 read-write，`--alignment-scan off|on|auto` 选择 N1，`--threads N`／`--map FILE`／`--trace FILE` 沿用同一会话。`--print-request` 只输出严格请求 JSON，不链接或写出；复杂 N3 配置可继续使用完整请求 API。stdout 是一条 JSON，成功结果来自同一发布核心。

该工具只完成显式对象到链接的组装。源码编译、包获取、版本解算、后端选择和 Runtime 构建由调用方负责；不是隐式包管理器。

`--check-output FILE`（可重复）先通过普通 SDK／输入快照和摘要检查，再验证所有待写路径不会覆盖显式输入、CRT、SDK 归档或描述符，包括硬链接。此模式只返回检查结果，不解析／链接／发布程序；与 `--print-request` 互斥。编译器在发布持久对象之前使用它，随后正式链接仍再次检查当前快照，预检查不能取代正式会话。
