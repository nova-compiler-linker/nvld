# 发布、版本与兼容策略

本文规定 NVLD 的版本号来源、发布物、可复现性、签名和回滚流程。它不把尚未验证的平台或能力写成已支持。

## 1. 版本号

工具版本来自 `CMakeLists.txt` 的 `project(nvld VERSION ...)`：

```cmake
project(nvld VERSION 0.1.1 LANGUAGES CXX)
set(NVLD_VERSION_SUFFIX "-dev" CACHE STRING ...)
```

- 开发构建默认 `NVLD_VERSION_SUFFIX=-dev`，`nvld --capabilities` 报告 `0.1.1-dev`。
- 发布构建必须传 `-DNVLD_VERSION_SUFFIX=`，报告精确版本（例如 `0.1.1`）。
- Git tag 使用 `v<version>`，例如 `v0.1.1`、`v0.2.0-rc.1`。
- tag 去掉 `v` 后必须与二进制版本完全一致；发布工作流会拒绝不一致。

版本语义：

| 变化 | 版本动作 |
|---|---|
| 命令行/库接口不兼容、协议 schema 变化 | 提升次版本或主版本，并在变更记录中说明迁移 |
| 新增向后兼容能力 | 提升次版本 |
| 仅修复、无接口变化 | 提升补丁版本 |
| 预发布 | 使用 `-alpha`、`-beta`、`-rc` 后缀，GitHub Release 标记 prerelease |

## 2. 协议与身份版本

工具版本不等于协议版本。以下标识独立演进，不能随工具版本静默改变：

| 标识 | 当前值 | 位置 |
|---|---|---|
| 请求 schema | `1` | `--request` / `nvld-compiler-link` |
| 能力 schema | `1` | `nvld --capabilities` |
| 对象 ABI | `nvc-nova-2.0-elf-v1` | capabilities / 请求 |
| Runtime family | `nova-runtime-v1` | capabilities / SDK |
| 静态链接扩展 | `nvc-2.0-static-link` | capabilities / 请求 |
| N1 扩展 | `nvld-align-scan-v1` | capabilities |
| N2 扩展 | `nvld-resolution-certificate-v1` | capabilities |
| N3 扩展 | `nvld-joint-startup-order-v1` | capabilities |
| N2 shape / policy | `shapeVersion=2`、`policyVersion=4` | `include/nvld/cache/Shape.h` |
| SDK 目标 | `x86_64-unknown-linux-gnu` | 请求 / SDK |

兼容规则：

- 新增可选请求字段可以保持 schema 1；删除、改义或改变默认行为必须提升 schema。
- 影响解析选择的读取必须更新 N2 shape/policy 版本，否则旧证书必须失效。
- 改变对象记录、Runtime 契约或 SDK 实体身份时，缓存必须按新身份失效，不能复用旧证书。
- 发布包必须携带 `SOURCE_INFO.json` 中的 capabilities，便于调用方判断支持范围。

## 3. 发布物

每个宿主生成一个归档：

```text
nvld-<version>-<platform>-<arch>.tar.gz     # Linux/macOS
nvld-<version>-<platform>-<arch>.zip        # Windows（端口完成后再启用）
nvld-<version>-<platform>-<arch>.tar.gz.sha256
```

归档内：

```text
nvld-<version>-<platform>-<arch>/
  bin/                        六个发行二进制
  share/doc/nvld/             README、构建/发布说明、benchmark 汇总
  SOURCE_INFO.json            版本、提交、tag、目标、capabilities、构建环境
  SHA256SUMS                  归档内所有文件的摘要
  SHA256SUMS.asc              可选 GPG 分离签名
```

当前只发布 Ubuntu 和 macOS 宿主包；Windows 包在端口和实机验证完成前不发布。三个宿主包都只生成 Linux x86-64 ELF，不表示支持 PE/Mach-O 输出。

## 4. 打包

```sh
cmake --preset clang-release -DNVLD_VERSION_SUFFIX= -DNVLD_BUILD_BENCHMARKS=OFF
cmake --build --preset clang-release --parallel
ctest --preset clang-release
cmake --install build/release --prefix build/stage

python3 tools/package-release.py \
  --stage build/stage \
  --output dist \
  --version 0.1.1 \
  --tag v0.1.1 \
  --require-clean \
  --source-archive
```

脚本会：

- 校验六个二进制、文档和 `--capabilities` 版本；
- 写入 `SOURCE_INFO.json` 和 `SHA256SUMS`；
- 用固定的 mtime/uid/gid 生成确定性 tar.gz/zip；
- 输出归档的 SHA-256；
- 可选 `--gpg-key` 生成 `SHA256SUMS.asc`；
- 可选 `--source-archive` 生成 `git archive` 源码包。

## 5. 可复现性与来源

- `SOURCE_DATE_EPOCH` 默认取当前提交的 committer 时间；CI 和本地都应显式固定。
- 归档内文件按路径排序，mtime 固定，uid/gid 为 0，避免打包机差异。
- `SOURCE_INFO.json` 记录提交、tag、版本、目标、capabilities 和 GitHub run 信息。
- 发布工作流从 tag 触发，校验 tag 指向 main 的提交；不从任意分支发布。
- 校验和与签名是发布门槛；没有校验和的归档不得进入 Release。

## 6. 签名

GPG 签名是可选的供应链增强：

```sh
python3 tools/package-release.py ... --gpg-key "$GPG_KEY_ID"
```

CI 只在仓库配置了 `GPG_PRIVATE_KEY` 和 `GPG_KEY_ID` secret 时签名；没有密钥时跳过，不伪造签名。公钥应发布在 README 或 Release notes 中，消费方用：

```sh
gpg --verify SHA256SUMS.asc SHA256SUMS
sha256sum -c SHA256SUMS
```

签名只覆盖 `SHA256SUMS`，归档本身由摘要绑定。

## 7. 分支、tag 与变更记录

- 开发在 `main`；发布 tag 必须指向 `main` 上已通过 CI 的提交。
- 不改写已发布 tag；修复用新补丁版本。
- 变更记录从上一个 tag 到当前 tag 的提交生成，按 `feat`、`fix`、`docs`、`perf`、`build` 分类；不把内部草稿或未验证性能写进 Release notes。
- Release notes 必须包含：版本、目标 profile、支持宿主、已知限制、校验和位置、升级/回滚说明。

## 8. CI 与发布工作流

`.github/workflows/ci.yml`：

- Ubuntu：Debug、Release、ASan/UBSan 三套构建 + CTest；
- macOS：Debug、Release 构建 + CTest（结构检查，跳过 Linux 执行）；由仓库变量 `NVLD_MACOS_RUNNER` 指定 runner 标签，未设置时跳过；
- fuzz 构建检查；
- benchmark 冒烟（小规模，不比较性能）；
- 安装/打包冒烟；
- Windows 可移植性探针（非阻塞，默认关闭；`NVLD_WINDOWS_PROBE=true` 时运行）。

当前仓库是私有仓库，现有计划不提供 macOS runner；因此 CI 默认只跑 Linux。设置 `NVLD_MACOS_RUNNER` 后，CI 和 release 才会加入 macOS 构建。不要把“默认跳过”写成“macOS 已验证”。

`.github/workflows/release.yml`：

1. 校验 tag 格式、tag 版本与 CMake 版本、tag 是否在 main；
2. 动态构建矩阵：Ubuntu 默认参与；仓库变量 `NVLD_MACOS_RUNNER` 非空时加入 macOS；
3. 生成校验和，存在 GPG secret 时签名；
4. 上传归档和 `SOURCE_INFO.json`；
5. 创建 GitHub Release，附源码包、归档、校验和、Release notes。

发布前必须在目标 Linux x86-64 跑完 `ctest` 和首轮 benchmark；benchmark 结果不阻塞版本发布，但 Release notes 必须标注“性能结论仅适用于对应环境和输入”。

## 9. 发布检查表

- [ ] CMake 版本已提升，`NVLD_VERSION_SUFFIX` 在发布构建中为空。
- [ ] tag 为 `v<version>`，指向 main 上通过 CI 的提交。
- [ ] Ubuntu 和 macOS 构建、CTest 通过；Linux 实机执行通过。
- [ ] `nvld --capabilities` 的 version 与 tag 一致。
- [ ] `SOURCE_INFO.json` 含提交、tag、目标、capabilities。
- [ ] 归档可复现：同一 `SOURCE_DATE_EPOCH` 重跑摘要一致。
- [ ] `SHA256SUMS` 校验通过；有密钥时签名验证通过。
- [ ] Release notes 包含支持矩阵、已知限制和回滚方式。
- [ ] 不发布 Windows 包，直到端口和实机验证完成。

## 10. 回滚

- 撤回 Release 不删除 tag；将 tag 标记为 yanked，并在 notes 中说明原因。
- 消费方回退到上一个通过校验的归档；缓存按 `SOURCE_INFO.json` 的协议/版本身份失效，不手工复用旧证书。
- 若协议 schema 变化导致不兼容，必须发布新的主/次版本，不能靠覆盖旧归档修复。

## 11. 相关文档

- [构建、安装与源码交付](building.md)
- [Benchmark 基础设施](../benchmarks/README.md)
- [Benchmark 汇总](benchmark-report-2026-12-10.md)
- [工程契约](engineering-contract.md)
