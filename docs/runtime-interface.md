# Runtime C ABI 的声明到 SDK 交接

`tools/runtime-interface.py` 读取真实共享 `nvc/runtime/ABI.h`，生成临时 C++ 类型反射程序，用宿主 C++17 编译器取得每个 C 声明的函数类型，再生成固定 SysV AMD64 的 Runtime 实体；同时用显式 `llvm-nm` 核对当前归档的全部 `__nova_*` 强函数定义。没有维护第二张手写函数签名表，也不从 ELF 猜源语言契约。

```sh
python3 tools/runtime-interface.py \
  --include-root /path/nvc/include --cxx /path/clang++ \
  --nm /path/llvm-nm --archive /path/sysroot/usr/lib/nova/libnova_runtime.a \
  --output runtime-interface.json
```

输出记录 schema、固定 target／Runtime ABI、共享头文件和归档摘要，以及可放入 SDK `provides` 的实体数组。归档路径为规范绝对路径，必须与 SDK 声明的实际 Runtime 归档一致；如经 sysroot 导入，应将实体 archive 转为相同的 sysroot 路径再交给 SDK binder。记录生成使用私有头文件／归档快照，输出禁止覆盖源文件并原子替换。

逻辑类型使用明确的 `native-c-abi-v1` 描述符，区别于 Nova 语言函数／uni 包的语义签名。物理规则固定为 AMD64 SysV：指针、i32／i64、bool i1 zeroext，以及 `String{ptr,i64}` 的双 eightbyte 参数／结构返回。未知类型导致编译失败，必须先补固定 ABI 规则；不会静默产生一个通用指针。头文件已有布局 static_assert，生成器再核对 Runtime v1 与 String／指针布局。

消费者需要使用同一 Runtime C ABI 描述策略来声明需要的 Runtime 实体；不能把这些 native 参数描述符直接冒充语言层 `uni` 的接口。此工具也不生成 Nova main／类布局／uses，后者仍归编译器实际语义生成阶段。

归档少了声明、多了未声明的保留符号、定义非强函数或重复定义都会拒绝。测试用明确标注的少量 C 声明和 ELF 符号检查展开、bool 属性、结构返回、JCS 摘要、SDK schema 接收与失败保留；真实 Runtime 归档另行集成，不以测试替身替代。
