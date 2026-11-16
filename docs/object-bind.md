# 后端对象与 Nova ABI 记录交接

`nvld-object-bind INPUT.o RECORD.json OUTPUT.o` 将生产者明确提供的 schema 1 记录附加为非分配 `.nova.abi`。输入必须是真实 AMD64 ELF64 LE ET_REL，JSON 必须通过 Nova 实体、摘要、目标、物理契约与冻结布局检查。工具不从 IR 或机器码猜测语言身份、调用约定、类布局和 uses。

附加前核对 provides 的强全局 ELF 定义、函数执行节／storage 大小对齐和可写性；入口还需真实 Nova 函数和 C `main` adapter。完整链接仍检查当前选中提供者、SDK、跨对象布局依赖、角色与入口唯一性。per-object 检查不能替代这些全程序约束。

所有原始节索引、符号、重定位和已有节内容保留；仅追加 metadata、新的节名字符串表和节头表。输出使用当前 ELF 扩展节计数／名称索引编码。旧对象保持不变；同一记录重复绑定产生相同字节并报告 `already-bound`，已有不同记录必须由生产者重新生成对象，工具不会覆盖它。

输出禁止覆盖对象或 JSON，包括硬链接；私有临时文件完整复读、摘要核验后原子发布为普通对象文件。使用 `nova::bindObjectRecord` 可直接处理内存对象，文件包装位于 `driver/ObjectBind.h`。生产 `nvld` 无须调用该子进程。

CLI 集成检查让真实汇编对象先经该工具绑定，再进入完整 NVLD 请求、N1／N2／N3、SDK 绑定及 ABI 拒绝路径。记录由测试 fixture 明确提供；此检查不声称 NVC 已从真实语言语义生成全部记录。NVC 的实际生产者交接检查另外记录，不以此 fixture 代替。


编译器可显式使用 `nvld-object-bind --declarations INPUT.o DECLARATIONS.json OUTPUT.o`。declarations 保留相同语义字段，实体可省略 id／contract-digest，entry／uses 的 id 可直接给 identity，类 base 可给 class-layout identity，virtual slot 可给完整 function contract。materializer 只计算 JCS 身份和契约摘要并解析引用，不补造函数签名、布局或 uses。已有摘要必须与声明一致；未知字段、重复键、无效契约、未提供的入口和不属于 needs 的 uses 继续拒绝。产物仍是完全相同的严格 schema 1 ABI 帧；未指定该选项时不接受草稿格式。

编译器声明可在 static-link 扩展附带 `runtime-requirements`，每项给出真实调用的 `symbol`、`physical` 和可选 `location`。此时必须同时传入 `--runtime-interface FILE`，文件由 [Runtime 接口生成器](runtime-interface.md) 从共享头文件和实际归档生成。绑定器检查固定 target／family／logical-type-policy、归档当前 SHA-256 与格式，再按符号精确匹配物理签名，将共享接口中的严格 Runtime 实体加入 needs 和 direct-call uses，随后去掉该草稿字段。缺少或歧义提供者、调用签名冲突、陈旧归档均拒绝；不会仅按符号名假定 Runtime ABI 兼容。输出也不能覆盖接口文件或所绑定的归档。
