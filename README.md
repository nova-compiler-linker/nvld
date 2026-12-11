<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/brand/png/nova-lockup-horizontal-white.png">
    <img src="assets/brand/png/nova-lockup-horizontal-color.png" width="360" alt="Nova">
  </picture>
</p>

<h1 align="center">NVLD · Nova 链接器</h1>

<p align="center">静态 Linux x86-64 ELF 链接器，在链接期校验 Nova ABI、SDK 与 Runtime。</p>

<p align="center">
  <a href="https://github.com/nova-compiler-linker/nvld/actions/workflows/ci.yml"><img src="https://github.com/nova-compiler-linker/nvld/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
  <a href="https://github.com/nova-compiler-linker/nvld/releases"><img src="https://img.shields.io/github/v/release/nova-compiler-linker/nvld?display_name=tag" alt="Release"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-Apache--2.0-blue" alt="License"></a>
  <img src="https://img.shields.io/badge/C%2B%2B-17-blue" alt="C++17">
</p>

<p align="center">
  <img src="docs/architecture/pipeline.png" width="900" alt="NVLD architecture">
</p>

NVLD 将独立编译的 Nova 模块、原生对象和固定 GNU SDK 链接为静态 `ET_EXEC`，并检查跨模块函数、存储、冻结类布局和入口契约。生产链接器不链接 LLVM/LLD 库，也不调用系统链接器。

## 亮点

- **完整静态链接**：ELF/归档、COMMON/COMDAT、TLS/IFUNC/EH、AMD64 重定位与原子发布。
- **Nova 原生**：接入 `nvc --emit=exe`、Runtime/SDK、对象 ABI 绑定和编译器链接入口。
- **可验证**：确定性产物、N2 解析证书、N3 启动排序、CTest/Benchmark 与 QEMU 交叉执行。

## 快速开始

```sh
git clone https://github.com/nova-compiler-linker/nvld.git
cd nvld
cmake --preset clang-release
cmake --build --preset clang-release --parallel
ctest --preset clang-release
./build/release/nvld --capabilities
```

## 文档

[架构总览](docs/architecture/README.md) · [构建与安装](docs/building.md) · [发布与版本](docs/releasing.md) · [Benchmark 汇总](docs/benchmark-report-2026-12-10.md) · [工程契约](docs/engineering-contract.md)

## 状态

目标为 Linux x86-64 / ELF64，当前 `v0.1.1`。Windows、PE/Mach-O、动态链接/PIE/LTO、LLD 细粒度 N2 与完整 N3 实验是明确非目标。

## 许可证

[Apache-2.0](LICENSE) · [NOTICE](NOTICE)
