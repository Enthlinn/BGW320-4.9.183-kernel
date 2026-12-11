# BGW320-505 Linux 4.19.183

本仓库是 BGW320-505（BCM96858）的内核源码与云构建备份。

## 来源与范围

- 基线：Broadcom `bcmlinux` 4.19.183，`bcm_5.04L.02p1`（`c2343b632`）。
- 集成：原备份中的 BGW320-505 适配，以及 Merlin HND 5.04 GPL 树中的 `bcmdrivers`、`bcmkernel`、`shared` 源码子集，统一放在 `vendor/broadcom/`。
- 配置：`configs/bgw320_505_defconfig` 是本地阶段 2 已成功构建的配置；`configs/k3175_cfg.txt` 保存原厂配置文档。
- DTS 使用 `spin-table`，四个 CPU 的 `cpu-release-addr` 均为 `<0x0 0xfff8>`。

这里不包含泄漏的 SDK 源文件，也不包含闭源 WiFi 等预编译模块。工具链和原厂 `cmplzma`/`lzmacmd` 预编译件不进入 Git 源码树，而由本仓库的 `toolchain-v1` release 提供。

## GitHub Actions 构建

向 `main` 推送或在 Actions 页面手动运行 **build-bgw320-kernel**。workflow 使用 `contents: read` 权限，通过 `GITHUB_TOKEN` 下载并校验 release 资产，安装 gcc-11 等原生构建依赖，然后真实执行 `Image dtbs`，并生成 `vmlinux.lz`。

每次成功构建上传 `bgw320-505-kernel-<commit>` artifact，包含：

- `Image`、`System.map`、`bgw320-505.dtb`；
- 最终 `.config`、`vmlinux.lz`；
- 上述文件的 `SHA256SUMS`。

也可用 `scripts/build-bgw320.sh` 复现；需先设置 `TOOLROOT` 指向解包后的 `toolchain-v1` 目录，可选设置 `CMPLZMA`、`OUT_DIR`、`KBUILD_OUTPUT` 和 `JOBS`。

**尚未上板验证。** 云编译成功仅表示源码和构建链路可用，不代表硬件启动、驱动或外设已经验证。
