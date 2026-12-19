# BGW320-505 Linux 4.19.183 完整编译包

本仓库是 BGW320-505（BCM96858）的 **4.19.183 完整可编译/可刷写包**：包含 Linux 4.19.183 + Broadcom/Merlin GPL 内核源码、可重建生产内核的预编译厂商对象、4.19.183 模块与固件、设备 rootfs overlay、OpenClash 核心，以及一键构建 rootfs 镜像和完整刷机包的脚本 / GitHub Actions。

设计参照 [ImmortalWrt-BGW320-505-kernel-4.1.45](https://github.com/Enthlinn/ImmortalWrt-BGW320-505-kernel-4.1.45)，但按 4.19 的启动方式做了关键调整：

- **内核和 DTB 已内嵌在 rootfs 分区**（固件镜像 `immortalwrt-bcmbca-bcm96858-bgw320-505-squashfs-sysupgrade.img` 偏移 `0x08000000` 的 OS 容器：`vmlinux.lz` + `96858-rdpa419.dtb`）；CFE 0033 直接从同一槽的 rootfs 读取内核/DTB。
- **bootfs 分区（`/dev/mmcblk0p2`、`/dev/mmcblk0p6`）不再写入、不再克隆、不再需要生成 `bootfs.img`**。升级脚本只写非活动槽 rootfs 并 bump mdata 的 seq，bootfs 保持板上的 CFE 0033 基线不动。
- 因此与本仓库 CI 产物对应的是 **rootfs-only 完整刷机镜像**（直接是 `immortalwrt-bcmbca-bcm96858-bgw320-505-squashfs-sysupgrade.img`，云编译完成即发布到 GitHub Release），而不是 4.1.45 的三件套（`Image` / `bootfs.img` / `rootfs.img`）。内核仍可从源码 + 工具链独立构建并用于更新 rootfs 里的 OS 容器。

## 仓库内容

```
configs/bgw320_505_defconfig   # 生产配置（含 BPM/ENET/NFT/IMQ/BCM KF 等）
arch/arm64/boot/dts/...        # 4.19 内核 DTS（bgw320-505 等）
Makefile / Kconfig             # 并入 vendor/broadcom 布局及 Kconfig.bcm*
vendor/broadcom/               # Broadcom/Merlin GPL 源码、预编译对象、PHY 固件
  bcmkernel/                   # BCM kernel glue（blog/nbuff/bcm_skbuff/...）
  bcmdrivers/                  # GPL 驱动源码 + 构建时需要的预编译 .o / 固件
  shared/                      # shared/opensource 头文件与驱动
  rdp/                         # rdpa_gpl/bdmf 头文件与 GPL 源码
  router/fltr/                 # ASUS/Merlin fltr 过滤驱动
scripts/
  build-bgw320.sh              # 构建 Image/System.map/bgw320-505.dtb/.config
  build-rootfs.sh              # 一键组装 4.19 可刷写固件镜像（调用 rootfs/scripts）
  fetch-base.sh                # 下载并校验固定版本 ImmortalWrt 25.12.2 armsr base
  mk-vmlinux-lz.py             # 生成 vmlinux.lz（默认 la=0x80000）
  mk-os-container.py           # 生成/嵌入/校验 rootfs 里的内核+DTB 容器
  mkdtb_rdpa.py                # 从厂商 DTB 生成 prebuilt/96858-rdpa419.dtb（需 dtc）
rootfs/
  files/                       # 设备 overlay（4.19 init 脚本、netifd 无线、LuCI、nft 等）
  prebuilt/modules/4.19.183-extra.tar.gz  # 119 个 4.19.183 extra ko（51 驱动 + 68 nftables）
  scripts/build-image.sh       # 解 base→overlay→模块→squashfs→补长→嵌 OS 容器
  scripts/{deletions,modes}.txt
  seed-armsr-armv8.config / base-overrides.config
prebuilt/
  96858-rdpa419.dtb            # 4.19 RDPA/1GiB 生产 DTB（60,683 B，md5 954140…）
  vendor-dtb/3175_bgw320_505.dtb
  openclash/clash-linux-arm64.tar.gz
.github/workflows/build.yml    # kernel + rootfs-image + release
```

### 闭源/预编译说明

- WiFi 驱动源码目录 `vendor/broadcom/bcmdrivers/broadcom/net/wl/` 不在本仓库（闭源）；板级运行用的是 `rootfs` 中的 4.19.183 `wl.ko/dhd.ko`（由已适配的源码/厂商二进制产出）。
- 为了让生产配置在纯源码仓库 + 公开 runner 上真正构建出**与板上相同配置**的内核（`CONFIG_BCM_BPM=y`、`CONFIG_BCM_ENET=m`），仓库保留以下无法从公开源码编出的厂商对象/固件：
  - `vendor/broadcom/bcmdrivers/broadcom/char/bpm/impl1/bcm_bpm.o`
  - `vendor/broadcom/bcmdrivers/opensource/phy/prebuilt/{phy_drv.o,phy_drv_brcm.o,gpy211.o}`
  - `vendor/broadcom/bcmdrivers/opensource/phy/firmware/*.bin`（7 个 PHY firmware）
- `rootfs/prebuilt/modules/4.19.183-extra.tar.gz` 内置 4.19.183 extra/nftables 模块；`rootfs/files` 里还带设备初始化、4.19 专用脚本、OpenClash 配置和 rootfs overlay 所需文件。

## 本地构建

### 1. 内核

依赖：x86_64 Linux、`gcc-11`（host）、`make`/`bc`/`bison`/`flex`/`libssl-dev`/`libncurses-dev`/`libelf-dev`，以及 `toolchain-v1` release 的交叉工具链。

```bash
# 工具链可从本仓库 toolchain-v1 release 下载：gcc-5.5.0-nolibc.tar.gz、hostlibs.tar.gz 等
TOOLROOT=/path/to/toolchain-root scripts/build-bgw320.sh
# 产物：out/Image out/System.map out/bgw320-505.dtb out/.config out/SHA256SUMS
```

`scripts/build-bgw320.sh` 会用 `configs/bgw320_505_defconfig` 跑 `olddefconfig`，再 `make Image dtbs`。生产配置已启用 BPM/ENET、nftables、IMQ、BCM KF 等；本机验证产物大小：`Image` 10,227,720 B、`System.map` 2,440,203 B、`bgw320-505.dtb` 6,301 B。

> **内核 release 必须严格为 `4.19.183`（不能带 `+`）**：4.19 的 `scripts/setlocalversion` 在 git 仓库里即使 `CONFIG_LOCALVERSION_AUTO=n`，只要没有 annotated tag 且未显式设置 `LOCALVERSION`，也会自动追加 `+`，导致 `uname -r=4.19.183+`，而 rootfs 模块目录和全部厂商模块 vermagic 都是 `4.19.183`，开机 kmodloader 找不到模块、bcmlibs 加载失败、整机无网络。`scripts/build-bgw320.sh` 已强制 `export LOCALVERSION=` 并断言 `kernel.release=4.19.183`；workflow 也会再次检查 `out/Image` 中的 `Linux version 4.19.183 `，任何带 `+` 的镜像会直接 CI 失败。

### 2. rootfs 镜像（完整可刷写包）

```bash
# 需要 python3、squashfs-tools (mksquashfs)、xz、gzip、curl
# 1) 内核已构建到 out/Image（或者已有 --kernel-lz）
# 2) 下载并校验官方 base（会自动缓存到 cache/ 并校验 sha256 406f7f…）
# 3) 生成 201,326,592 字节标准固件镜像（squashfs + OS 容器）
scripts/build-rootfs.sh

# 等价的显式参数：
scripts/build-rootfs.sh \
  --base cache/immortalwrt-25.12.2-armsr-armv8-rootfs.tar.gz \
  --kernel-lz out/vmlinux.lz \
  --dtb prebuilt/96858-rdpa419.dtb \
  --out-dir out-rootfs

# 只生成/校验 OS 容器：
python3 scripts/mk-os-container.py --check \
  out-rootfs/immortalwrt-bcmbca-bcm96858-bgw320-505-squashfs-sysupgrade.img
```

说明：

- 官方 base 固定为 `immortalwrt-25.12.2-armsr-armv8-rootfs.tar.gz`，SHA-256：`406f7fd685eb33440afa4cbab1bc87a715cad7e4639569e8d31b25333f5c8b36`。
- `build-rootfs.sh` 不传 `--kernel-lz` 时会自动用 `scripts/mk-vmlinux-lz.py` 从 `out/Image` 生成 `out-rootfs/vmlinux.lz`；也可用 `out/vmlinux.lz`。
- 默认输出文件名遵循 OpenWrt 固件命名格式 `immortalwrt-<target>-<subtarget>-<profile>-squashfs-sysupgrade.<ext>`：
  `immortalwrt-bcmbca-bcm96858-bgw320-505-squashfs-sysupgrade.img`（target=`bcmbca`，subtarget=`bcm96858`，profile=`bgw320-505`，后缀 `.img` 因为是 eMMC rootfs 原始分区镜像，不是 FIT `.itb`）。可用 `--image-name` / `BGW_IMAGE_NAME` 覆盖；大小固定 201,326,592 B（与 p3/p7 分区一致），内核+DTB 容器写入 `0x08000000`，squashfs 数据只占 128 MiB 之前空间（当前约 34 MB）。
- `rootfs/scripts/build-image.sh` 检查 base sha、安装模块 tar、覆盖 `rootfs/files`、按 `modes.txt` 修正权限、生成可复现 squashfs、嵌入并校验容器。
- DTB 可用 `python3 scripts/mkdtb_rdpa.py --base prebuilt/vendor-dtb/3175_bgw320_505.dtb --out prebuilt/96858-rdpa419.dtb` 重新生成（需要 `dtc`；当前产物 md5 `954140cde7b6c2e03019d556b9764d7d`）；CI 使用仓库已提交的 DTB 并校验 md5。

## 升级与刷机（bootfs 不动）

云编译完成（push main / workflow_dispatch）后会直接更新 GitHub Release `latest`，里面直接提供可下载的固件镜像文件：

`immortalwrt-bcmbca-bcm96858-bgw320-505-squashfs-sysupgrade.img`（201,326,592 B）+ `SHA256SUMS`

下载地址：
`https://github.com/Enthlinn/BGW320-4.9.183-kernel/releases/download/latest/immortalwrt-bcmbca-bcm96858-bgw320-505-squashfs-sysupgrade.img`

同时构建产物仍包含完整包 `bgw320-505-4.19.183-<ver>.tar.gz`：

```
immortalwrt-bcmbca-bcm96858-bgw320-505-squashfs-sysupgrade.img
VERSION             # 版本、rootfs_image 文件名、镜像/内核 md5+sha256、容器偏移等
SHA256SUMS
flash/install.sh
README.md
```

```bash
./flash/install.sh --host root@192.168.1.254            # dry-run，只打印命令
./flash/install.sh --host root@192.168.1.254 --apply    # 实际 scp + sysupgrade

# 也可以直接下载单文件后手工刷：
scp immortalwrt-bcmbca-bcm96858-bgw320-505-squashfs-sysupgrade.img root@192.168.1.254:/tmp/sysupgrade.img
ssh root@192.168.1.254 'echo <rootfs_md5> > /tmp/sysupgrade.md5'
ssh root@192.168.1.254 'sync; sysupgrade -n /tmp/sysupgrade.img'
```

升级脚本 `rootfs/files/lib/upgrade/platform.sh` 的行为（4.19 版）：

1. `platform_pre_upgrade`：检测当前槽位，导出 `ROOTFS_ACTIVE/TARGET`、`MDATA_*`（不再导出也无需 `BOOTFS_*`）；清理目标槽 overlay 以隔离配置（按原有 keep-config/全新规则）。
2. 可选的升级前 md5 闸门：`BGW_IMAGE_MD5` / `/tmp/sysupgrade.md5` / 镜像同目录 `.md5`。
3. **W1**：`dd` 写目标槽 rootfs（非活动槽的 `p3` 或 `p7`）并回读 md5 校验；失败立即中止，不写 mdata，旧槽继续生效。
4. **W2**：`mdata-bump.sh` 只 bump 目标槽对应的 mdata 两副本 seq 并做 CRC 校验；成功后重启切槽。没有 `mdata-bump.sh` 时退出码 2 并保持旧槽。
5. **不读取、不比较、不克隆、不写入 bootfs (`p2/p6`)**；`BGW_SKIP_BOOTFS` 已不再需要（脚本中已删除 W2 bootfs 逻辑）。CFE 从新槽 rootfs 的 `0x08000000` OS 容器读取内核+DTB；若新槽起不来，按 CFE 原生回退行为回到旧槽。

刷机前确认板子当前 bootfs 是已带 CFE 0033 的基线（2/3 号机当前即是）；本包不改动它。回滚：在旧槽仍有效时，sysupgrade 到旧版本 rootfs 或按原有 CFE/按键恢复流程处理。

## GitHub Actions

workflow：**build-bgw320-full**（`.github/workflows/build.yml`）

- `kernel`（ubuntu-22.04）：安装原生依赖，下载并校验 `toolchain-v1` 资产，构建 `Image/System.map/bgw320-505.dtb/.config`，用 `mk-vmlinux-lz.py --la 0x80000` 生成 `vmlinux.lz`，校验 `prebuilt/96858-rdpa419.dtb` md5；上传 artifact `kernel-4.19.183-bgw320-505`（含 `Image`、`System.map`、`bgw320-505.dtb`、`.config`、`SHA256SUMS`、`build/vmlinux.lz`、`build/vmlinux-lz.json`）。
- `rootfs-image`（ubuntu-24.04，needs kernel）：下载 kernel artifact，`fetch-base.sh` 下载并校验官方 base，`build-rootfs.sh` 组装完整 rootfs 镜像；断言大小 201,326,592、`mk-os-container.py --check` 通过、`platform.sh` 不再含 `BOOTFS_TARGET`；上传 artifact `immortalwrt-bcmbca-bcm96858-bgw320-505-squashfs-sysupgrade`（镜像文件名即标准固件名，另含 `BUILD-INFO.txt`、`os-container.bin/json`、`SHA256SUMS`）。
- `release`（push `main`、tag `v*`、`workflow_dispatch`；PR 不跑）：下载 kernel/rootfs artifacts，打 `bgw320-505-4.19.183-<ver>.tar.gz` 并上传完整包 artifact；同时把**原始 rootfs 固件镜像**以标准文件名直接发布到 GitHub Release：
  - push `main` / `workflow_dispatch`：创建或更新滚动 Release `latest`（tag `latest`），资产为 `immortalwrt-bcmbca-bcm96858-bgw320-505-squashfs-sysupgrade.img` 和 `SHA256SUMS`，并设为 latest；后续每次云编译自动覆盖为最新构建。
  - tag `v*`：创建/更新对应 tag 的 Release，资产为同一固件镜像 + `SHA256SUMS` + 完整包 tar。

触发方式：push `main`、PR、`workflow_dispatch`、tag `v*`。PR 只跑 kernel + rootfs-image 构建验证，不发布 Release；push `main` 自动更新 `latest` Release。

## 与 4.1.45 参考包的关系

- 相同：完整可刷固件包的仓库结构（rootfs overlay/prebuilt/脚本/CI/release 流程）、官方 base 加固定 SHA 校验、201,326,592 B rootfs 固件镜像、OpenClash 与设备脚本 overlay、sysupgrade 升级。
- 不同（4.19 专属）：
  - 内核镜像由 4.19 源码 + 生产配置构建，rootfs 版本号 `4.19.183`，模块目录 `/lib/modules/4.19.183/extra`；
  - 内核+DTB 容器嵌入 rootfs @ `0x08000000`，**没有 bootfs 构建/上传 job**，也不生成 `bootfs.img`；
  - 升级脚本删除 bootfs clone/写入（旧 W2 → 删除，mdata bump 变为 W2），不再写 `p2/p6`；
  - DTB 使用 RDPA 1GiB 的 `96858-rdpa419.dtb`，不是 4.1.45 的 CFE fallback DTB；
  - 4.19 模块（extra+nftables）全部在 `rootfs/prebuilt/modules/4.19.183-extra.tar.gz`，不再携带 4.1.45 模块 tar。

## 验证状态与注意

- 已在本地用生产配置（BPM=y, ENET=m）从本仓库源码 + `toolchain-v1` 工具链成功构建 `Image`（10,227,720 B）并完成标准固件镜像组装、容器校验（`ALL CHECKS OK`）。
- `2 号机`/`3 号机` 当前运行 4.19.183 #13 内核 + 4.19 rootfs（v8 及 LuCI 无线修复）；本仓库的 rootfs 完整包可用于后续 sysupgrade，**不会触碰 bootfs**。
- 刷机前确保板子能进入当前系统（SSH root）且有旧槽回退；WiFi 驱动 `dhd` 只能开机加载一次，不要在线重载。
- 本包中的 4.19.183 模块与 PHY/DTB 是固定二进制；若重新编译模块/内核改变 ABI，需同步替换 `rootfs/prebuilt/modules/4.19.183-extra.tar.gz` 并重新组装固件镜像。
