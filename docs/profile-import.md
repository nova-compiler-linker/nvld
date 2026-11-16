# 启动样本交接

`nvld --request ... --map link-map.json` 保存当前镜像身份、输入对象摘要和输入区间到最终地址的映射。采集器将该镜像的 PC／只读地址整理为下列 schema 1 JSON；工具本身不采集操作系统事件。

```json
{
  "schema": 1,
  "target": "x86_64-unknown-linux-gnu",
  "image-digest": "sha256:<当前 ELF 的 SHA-256>",
  "phases": [{
    "id": "startup",
    "weight": 1,
    "page-budget": 3,
    "samples": [
      {"address":"0x0000000000401000", "length":1, "kind":"code"},
      {"address":"0x0000000000400800", "length":8, "kind":"readonly"}
    ]
  }]
}
```

地址采用 `0x` 加 16 个小写十六进制数字。`length`、`weight` 和 `page-budget` 是非负 JSON 安全整数，weight 必须大于零。示例中的摘要和地址须由实际产物填写。

```sh
nvld-profile-import link-map.json samples.json startup-profile.json
```

导入器验证镜像摘要和权限，将地址区间拆成当前对象＋原 ELF 节索引＋节内区间，合并同阶段的重复／相邻访问。它不猜测堆地址、合成节、EH 或对齐填充属于哪个输入对象；未映射的字节与样本数量写入 stdout 报告。样本与映射权限冲突、映射重叠、范围溢出或没有任何可重排单元的有效访问时拒绝。输出文件在完整转换后原子替换。

生成的 profile 仍绑定每个对象的当前 ELF 摘要。把该文件及摘要放入请求的 `startup-order.profile` 后，NVLD 再验证当前输入、试探排序和正式布局。地址样本转换不构成启动延迟或缺页收益结论。
