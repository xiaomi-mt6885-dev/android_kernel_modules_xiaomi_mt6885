# Cezanne J10 的 vendor_boot 与 v4 启动流程

适用设备为 Redmi K30 至尊纪念版（Cezanne，MT6885），测试内核为 ACK 6.18.39。这里的 v4 指两个 Android 启动镜像的头版本。GPT 负责告诉引导程序去哪儿读，镜像头负责说明读出来的各段是什么。

这台机器把原来空的 `backup4` 改名为 `vendor_boot`，保留原有 LK。`boot` 放 GKI 内核，`vendor_boot` 放完整启动文件系统、板级设备树和启动参数。test104 升到 test105 时只更新了 `vendor_boot`。

## 1. 分区从哪来

原机的 `boot` 是 v2，分区表没有 `vendor_boot`。当时从已有的 `lk`、`lk2` 中都能找到 `vendor_boot` 和 `vendorbootimg_decap` 相关报错字符串。这是尝试双镜像的线索。test062 使用这套引导程序启动 Android 并回读分区成功，才确认这台机器能用下述布局。迁移期间没有刷写 LK。

| GPT 项 | 本机节点 | 迁移前 | 迁移后 | 容量 |
| --- | --- | --- | --- | --- |
| 42 | `sdc42` | `boot`，单镜像 v2 | `boot`，内核 v4 | 64 MiB |
| 44 | `sdc44` | `dtbo` | 原厂 overlay，内容不变 | 32 MiB |
| 57 | `sdc57` | `backup4`，备份逐字节全零 | `vendor_boot`，单个 PLATFORM 片段 | 64 MiB |

第 57 项的起止 LBA 始终是 2,677,248 到 2,693,631，包含首尾。共 16,384 个 4,096 字节的逻辑块。Linux 的 `/sys/class/block/sdc57/start` 用 512 字节为单位，同一起点显示为 21,417,984。

- 先把主、副 GPT、原 `boot`、`dtbo` 和完整 `backup4` 备份到电脑，校验两份分区表及镜像。原表第 57 项的名字是 `backup4`，表内没有同名的 `vendor_boot`。
- 主、副 GPT 的第 57 项只替换 UTF-16LE 名称。各自先重算分区项数组 CRC32，再将表头自身 CRC 字段置零，重算表头 CRC32。两份分区项数组必须一致。实测每份备份只有 19 个字节变化，全部位于名称和两个 CRC 字段。GUID、属性和分区边界都没变，`super`、`cust`、`userdata` 和 `recovery` 原地保留。
- 后来 test069 再次迁移时，先写入并回读原第 57 项的镜像，再依次更新和校验副表、主表，最后切换 `boot`。重启后核对 `by-name` 映射、分区哈希和 Android 状态。已有 `vendor_boot` 的设备更新驱动时无需再改 GPT。

这段操作有断电和原厂升级兼容风险。上述编号、容量和空白情况只在这台机器验证过，不能据此判断另一台设备的 `backup4` 可以覆盖。分区表备份、校验脚本和写入脚本保存在本机，仓库的构建脚本只生成文件。

## 2. 从 test058 单镜像到 test062 双镜像

沿用了 [Cannon 的分工](../cannon/split_boot_v4.py)。Cannon 的脚本从一对 v3 镜像出发，需要按顺序拼接两段 ramdisk。J10 从一个可启动的 v2 镜像出发，里面已经有完整的 ramdisk。第一次拆分的输入是已移植 6.18 的 `test058.img`。用当前 [cezanne_v4.py](cezanne_v4.py) 重拆，两个输出与存档的 test062 原版逐字节一致。

```text
test058  boot v2  ·  2048 字节对齐
  ANDROID! | Image.gz + 裸 FDT | gzip(cpio) | 64 字节 DT 表头及条目 + 同一份 FDT

test062 起  ·  两个镜像各段均按 4096 字节对齐
  boot v4         ANDROID! | Image.gz
  vendor_boot v4  VNDRBOOT | gzip(cpio) | 64 字节 DT 表头及条目 + FDT | ramdisk 表
  dtbo            原厂板级 overlay，继续单独保留
```

[pack.py](pack.py) 现在仍先在内存中组装并回读 v2 中间镜像。它从 MIUI V14.0.5.0 SJNCNXM 的 `official.img` 提取启动参数、基础设备树和 ramdisk，换入 `dl/Image.gz`，调整设备树并加入运行 ROM 的 fstab、早期 init、模块和固件。然后调用 `split()` 完成三件事。

1. **去掉重复的 DTB。** 核对 DT 表魔数 `0xd7b7ab1e`、长度和偏移 64 处的 FDT 魔数 `0xd00dfeed`。确认 kernel 尾部和表里的裸 FDT 完全相同，才剥去尾部副本。剩下的 17,892,254 字节与固定版本的 GKI `Image.gz` 完全一致。
2. **写两个 v4 头。** `boot` 头为 1,584 字节，沿用 OS 版本，ramdisk 和 signature 长度均为 0，cmdline 留空。`vendor_boot` 头为 2,128 字节，继承 v2 的板名、命令行和地址。kernel 为 `0x40080000`，ramdisk 为 `0x47c80000`，tags 和 DTB 均为 `0x4bc80000`。这些是头里的加载地址，和镜像内文件偏移分开计算。
3. **保留完整的 ramdisk 和带表的 DTB。** 原 gzip cpio 整段成为唯一的 `PLATFORM` 片段。片段表只有一项，长 108 字节，大小为压缩后的长度，相对 ramdisk 起点的偏移为 0，类型为 1，名称和 board ID 留空或填零。`bootconfig_size=0`。DT 段内部仍保留原表的 2,048 字节 page_size 字段，外层 v4 对齐为 4,096 字节。

### test105 sco-lk 的实际文件布局

| vendor_boot 内偏移 | 有效长度（字节） | 内容 |
| --- | ---: | --- |
| `0x000000` | 2,128 | v4 头，补齐到一页 |
| `0x001000` | 8,644,379 | 完整 gzip cpio |
| `0x840000` | 205,021 | 64 字节 DT 表结构和 204,957 字节基础 FDT |
| `0x873000` | 108 | 单项 vendor ramdisk 表 |
| `0x874000` 起 | 至 64 MiB | 完整分区镜像的尾部填零 |

每段起点由前一段结束位置向上对齐计算。替换模块后，压缩大小会变，需要同步更新头内 ramdisk 长度、DT 段长度以及片段表内的长度，重新计算各段位置。`0x840000` 只适用于上面这个成品。`fdtoverlay` 用原厂 overlay 做离线合并检查，写回镜像的是基础树。LK 还会修改运行时设备树，实际保留内存要用启动日志核对。

## 3. boot 里没有 ramdisk，Android 怎样启动

`vendor_boot` 的 cmdline 保留 `rdinit=/cezanne-init`。内核解开随启动传入的 ramdisk 后，先运行 [cezanne-init](init.c) 作为 PID 1。早期驱动都在 `/lib/modules`，挂载 Android 分区之前就能读取。

```text
LK 加载内核、ramdisk 和设备树
  → Linux 运行 /cezanne-init
  → mtk_wdt → cezanne-early → rpmb-mtk-core → ufs-mt6885 → phy-mtk-tphy → mtu3
  → 等待 super 和 RPMB，发现 super 后加载 isee
  → 按 /graphics.load 的顺序加载板级驱动
  → execve("/init")，进入 Android 启动流程
```

`graphics.load` 沿用了早期文件名，现已包含图形以外的驱动。test105 的启动记录中，0.587 秒运行 `/cezanne-init`，1.086 秒已发现 super 和 RPMB，5.934 秒记录到 DRM card0 和 DSI。7 个早期模块和 116 个清单模块均按序返回 0。这里统计的是早期加载记录，不能用压缩包里所有 `.ko` 的数量替代。

## 4. 后续怎么出包和复查

| 目的 | 入口 | 产物或检查点 |
| --- | --- | --- |
| 从源码构建基础双镜像 | [build-v4.sh](build-v4.sh) 和 [构建依赖](build-v4.md) | `OUT/v4-current/{boot,vendor_boot}.img`。`v4-base` 是中间产物 |
| 复现首次拆分 | [cezanne_v4.py](cezanne_v4.py) | 使用已适配的 v2 输入，产出按页对齐的两份文件 |
| 从 bt104 更新到 test105 | [integrate/pack.py](integrate/pack.py) 和 [复现命令](integrate/README.md) | 读取已校验的 bt104 和对应 overlay，更新 `.ko`、清单及基础 DT，生成 `sco-lk/vendor_boot.img` |
| 校验已保存的开机记录 | [integrate/accept.py](integrate/accept.py) 和 [实机报告](TEST105.md) | 比较三处分区哈希、启动 ID、SELinux、模块顺序、ADSP 与 BTCVSD |

从 `modules` 仓库根目录运行下列离线复查。需要本机存档，命令只在临时目录生成镜像文件。

```sh
set -eu
out=$(mktemp -d)
python3 -B cezanne/cezanne_v4.py ../out/test058.img "$out"
cmp "$out/boot.img" ../out/v4-062/boot.img
cmp "$out/vendor_boot.img" ../out/v4-062/vendor_boot.img
python3 -B cezanne/integrate/accept.py ../out/j10-069/all105
```

基础构建输出按页对齐，实机读回按整分区计算。比较 SHA-256 时先统一文件长度。例如 test062 的 `boot.img` 为 17,899,520 字节，补零到 64 MiB 后才和 test105 的 `boot` 回读一致。

| test105 整分区 | SHA-256 |
| --- | --- |
| boot | `24255d31c5635dfddfb8e82cdf60909985089da855453cae77da5d77e6cfe261` |
| vendor_boot | `0de76a0a739c86f36255b876f1b88ca8b32a42773f658c91b6cdd8a331e1cfed` |
| dtbo | `8594f92a3ed36f6ba21516f04a4e6ca84f6d2f1e2b3fb7e425ff4d24860c3c83` |

**更新与回退的边界。** 在现有布局、同一内核和匹配的模块 ABI 下，test104 到 test105 只需更新 `vendor_boot`。换 GKI 时要重新核对 `boot` 和模块符号版本。之前也验证过保留第 57 项新名称、回到 4.14 v2 启动的情况。完整恢复原厂布局还包括恢复原主、副 GPT 和 `backup4`。回到 4.14 本身不代表分区表已经还原。
