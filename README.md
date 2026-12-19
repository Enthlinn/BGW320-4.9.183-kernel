# BGW320-505 Linux 4.19.183 内核源码

本仓库是 BGW320-505（BCM96858）当前工作的 4.19.183 内核源码与云构建备份，源码同步自本机 `work/k419-hybrid/src/merlin` 工作树（对应已在 2 号机、3 号机运行的 4.19.183 #13 内核及 v8 rootfs 构建基线）。

## 来源与范围

- Linux 4.19.183（Broadcom bcmlinux / Merlin HND 4.19），含 Merlin 的 BCM KF 补丁（netfilter/nft 扩展、IMQ、ARM/ARM64 平台适配、BCM board/平台驱动等）。
- `vendor/broadcom/` 布局：
  - `vendor/broadcom/bcmkernel/`：BCM kernel glue（`blog`、`nbuff`、`bcm_skbuff`、`bcm_log`、`net/bridge` hooks、新增 `net/core/bcm_mtpa_compat.c` 等）。
  - `vendor/broadcom/bcmdrivers/`：Merlin GPL 树中的 BCM 驱动源码、头文件、`Kconfig.autogen`、`Makefile.autogen`（**不含** `broadcom/net/wl` 闭源 WiFi 源码/模块）。
  - `vendor/broadcom/shared/`：`shared/opensource`（`boardparms`、`utils`、`flash`、`drivers`、headers）。
  - `vendor/broadcom/rdp/`：Merlin GPL 的 `rdpa_gpl` / `bdmf` 头文件与少量 GPL 源文件（供 `shared` 的硬件初始化代码包含）。
  - `vendor/broadcom/router/fltr/`：ASUS/ Merlin `router/fltr` 过滤驱动源码；`net/netfilter/fltr` 软链指向这里。
- 构建集成：
  - 顶层 `Makefile` 在 `KBUILD_VMLINUX_MAIN` 之后 `include $(srctree)/vendor/broadcom/bcmkernel/Makefile.k419`，保持 BCM 驱动最后链接（与厂商 `Makefile.brcm_pre` 顺序一致）。
  - `Kconfig` 启用 `Kconfig.bcm_kf`、`Kconfig.bcm`、`Kconfig.asus`；`Kconfig.bcm` 的 `Kconfig.autogen` 路径与 `vendor/broadcom/bcmdrivers/Kconfig.autogen` 均指向新 vendor 布局。
  - `vendor/broadcom/bcmdrivers/Makefile` 会在构建时创建 `bcm9$(BRCM_CHIP)`（如 `bcm96858 -> implN`）软链并把 BCM `built-in.a` 加入 `KBUILD_VMLINUX_MAIN`。
  - `scripts/build-bgw320.sh` 和 GitHub Actions 流程不变。
- 不包含泄漏的 SDK 源文件、闭源预编译模块或二进制固件：
  - 同步时已排除 `vendor/broadcom/bcmdrivers/broadcom/net/wl/`（283 MB 的 WiFi 源码/预编译树）；
  - 已排除所有 `.o`、`.a`、`.cmd`、`.ko`、`.so`、`.bin` 构建产物和预编译二进制（包括厂商的 `bcm_bpm.o`、`prebuilt/phy_drv*.o`、PHY firmware `.bin` 等）。
  - 因此完整生产固件的构建仍需要 Broadcom 侧未入库的预编译对象；本仓库提供 GPL 源码备份和源码可构建的云编译验证。

## 配置

- `configs/bgw320_505_defconfig`：从当前工作内核配置同步。为了让仓库在没有闭源预编译对象的条件下也能独立通过 `make Image dtbs`，关闭了两项依赖预编译对象且会在纯源码构建中失败的配置：
  - `CONFIG_BCM_BPM`（需要厂商 `bcm_bpm.o`）
  - `CONFIG_BCM_ENET`（会强制把依赖 `prebuilt/phy_drv*.o` 的 `opensource/phy` 链接进 vmlinux）
  其余 BCM KF / nftables / PON / board / 平台驱动等选项保留。生产镜像配置与此的差异仅是上述两项及云环境不构建的 `=m` 模块。
- 旧的 `Kconfig.k419` 最小平台配置已移除（当前源码树使用完整 BCM Kconfig）。
- DTS `arch/arm64/boot/dts/broadcom/bgw320-505.dts` 使用 `spin-table`，四个 CPU 的 `cpu-release-addr` 为 `<0x0 0xfff8>`。
- 本仓库构建需要 `toolchain-v1` release 提供的工具链；云构建 workflow 会自动下载并校验。

## GitHub Actions 构建

向 `main` 推送或在 Actions 页面手动运行 **build-bgw320-kernel**。workflow 使用 `contents: read` 权限，通过 `GITHUB_TOKEN` 下载并校验 release 资产，安装 gcc-11 等原生构建依赖，然后真实执行 `Image dtbs`，并生成 `vmlinux.lz`。

每次成功构建上传 `bgw320-505-kernel-<commit>` artifact，包含：

- `Image`、`System.map`、`bgw320-505.dtb`；
- 最终 `.config`、`vmlinux.lz`；
- 上述文件的 `SHA256SUMS`。

也可用 `scripts/build-bgw320.sh` 复现；需先设置 `TOOLROOT` 指向解包后的 `toolchain-v1` 目录，可选设置 `CMPLZMA`、`OUT_DIR`、`KBUILD_OUTPUT` 和 `JOBS`。

## 验证状态

- 本仓库源码已在本机用 `olddefconfig` + `make Image dtbs` 验证通过（gcc 5.5 交叉工具链 + gcc-11 host）；云端 workflow 会在 push 后自动验证。
- 对应固件已在 2 号机、3 号机上实际运行验证：4.19.183 #13 内核、三频 WiFi、SFP AE10、1G EGPHY、nftables/HW offload 等（详见本机工作区验收记录）。
