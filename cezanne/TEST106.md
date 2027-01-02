# 红米 K30 至尊纪念版 Cezanne · test106 离线候选

2027-01-02。设备为 J10 / MT6885，基线为 test105 sco-lk 的 ACK 6.18.39。test106 仅做离线构建、模拟和镜像复核，未连接设备、刷写或验证开机。Wi-Fi 不在本次范围内。

## 文件和回退

| 文件 | 大小及 SHA-256 |
| --- | --- |
| 本目录 `vendor_boot.img` | 64 MiB · `2d0f588ed9152a4b8db1d55123f82225c7d8ed1970f13ef5065a96b72635bed2` |
| 上级目录 `cezanne-test105-sco-lk-v4/vendor_boot.img` | 64 MiB · `0de76a0a739c86f36255b876f1b88ca8b32a42773f658c91b6cdd8a331e1cfed` |

仅供已有 J10 双镜像布局、配套 boot 和 DTBO 的设备。沿用 v4 的单个 PLATFORM 片段。没有改变分区表、boot、DTBO、基础 DTB 或叠加后的 DTB。只有一个 vendor_boot 分区。105 曾在约 55 秒观察到 Android 启动完成，123 个模块加载返回 0。回退时用上表中已复核的 105 整张镜像恢复同一个 vendor_boot 分区，保留原配套 boot 与 DTBO。不要与其他机型、原厂单镜像布局或台架模块混用。先确认有足够电量及可用的恢复途径，电脑 USB 供电曾出现净放电。

## 已打包的变更

| 模块 | 改动 | 等实机验证 |
| --- | --- | --- |
| 新增 j10-simtray | 只读 GPIO43 原值。保留 SIM 热插拔复用 | `/sys/bus/platform/devices/odm:simtray/status` 的 0/1、插拔极性及基带热插拔 |
| 新增 j10-touchfeature，替换 gt9896 | 设备名、触控厂商查询、7 项模式、普通触控报文的 FOD 键和重合面积。核验固件版本后才接受控制命令 | 多点、抬手、锁屏恢复、游戏和方向、FOD 释放。FOD 初始查询值及范围与原版有差异。未接入熄屏手势和指纹认证 |
| 替换 mt6359p-battery | 同一锁存窗口读取有符号电流及平均值，平均值无效时回读即时电流。首次必须成功采样，失败不刷新缓存 | 插拔时方向、温度、平均电流、SOC 和重启恢复。fuelgauged 循环重启仍待解决 |
| 替换 j10-camera-idle 和 j10-cam-aux | 对 5 颗传感器的 26 种模式补 3133、3134、3135 三个增益和曝光查询，隔离选择与错误处理 | 105 的 CameraService 为 0，4.14 为 7 个设备，其中普通相机 3 个。还缺完整枚举、收帧、ISP、DMA、HAL 与拍摄 |
| 替换 j10-fsa4480 | 热重启恢复 USB 路径，失败重试并回读核实。加载顺序调至 j10-tcpm 前 | USB 连接、热重启、PD 协商。保留 PD096，固定 Rd 还无法识别 Ra/Ra，模拟耳机未闭环 |
| 替换 gps_drv_dl_v010 | V010 四路 DMA 限制在实际 1 MiB 预留池内，映射有误时停止 | GNSS 开关、定位与恢复。B13/B14 反向状态缺地址，ioctl 21 仍报 EFAULT，ConnInfra 未改 |

`graphics.load` 有 118 项，另有 7 个早期模块，共 125 个。旧版 SCO 及蓝牙模块保持原样。105 仅在手机侧确认蓝牙打开、双向 BTCVSD PCM 节点可见。自动回连、A2DP 和通话音频需要外设。106 需要重新核对手机侧状态。

## 独立候选

`optional/` 里的 KernelSU v3 包没有安装，也没有合入镜像。两个包沿用各自 v2 的模块 ID，安装会更新对应旧版。先验收裸镜像，再逐个验证。GM30 包在启动后等待有效记录和节点，只有周期数据缺失时才导入并回读。媒体堆包在三个启动阶段核对两个 mtk_mm 节点，目标为 0440 system:camera。没有放宽 SELinux 或改充电参数。两份说明与 ZIP 放在一起。

以下模块保留在 WSL 的 `out/j10-069/all106`，均未加入启动清单。台架加载须逐项确认设备归属和供电条件。

| 目录 | 已离线完成 | 仍缺 |
| --- | --- | --- |
| fgd | 独立 j10-fgd 的 19 项只读查询和错误处理 | 完整 GM30 事件、配置表、算法和守护进程交接 |
| bq | BQ25968 的 9 个 ADC 与 5 个实时告警 | 芯片核验、保护和启泵。未开启 33 W |
| thermal、thermal-parent | 两颗 MT6315 高低温 IRQ 消费端和独立父域候选，默认关闭 | EINT 1、167 归属、清除与唤醒。父模块与在用调压器同名，禁止混装 |
| pm、sspm | 休眠历史、SSPM 共享内存布局与只读 mailbox 3 | 时钟所有权、IPI 握手、调频、调压和深睡 |
| dvfsrc | 对照 4.14 的 22 种 VCORE 与 DDR 组合读取当前档位，切换中拒绝样本 | 手动读取时只检查门控，无法保持时钟。固件状态、实际电压和频率均未测 |
| accdet | 独立 FSA4480 和 DTB 的 AB 分型、按键、去抖与校准 | 与已打包版本互斥，CC 和偏置待验 |
| seninf | 8 路 CSI2 双采样和 GET_ISP_CLK、GET_CSI_CLK | 打开会切换供电和 MUX，尚未收帧 |
| multimedia/control | VCU 共享区和编解码能力查询 | vpud、VDEC、VENC、IOMMU 和真实编解码 |

相机台架检查工具已单独重编。旧版 idle 检查错误地查找 j10_sen_enum。后续使用 WSL 下 seninf-check/j10-sen-idle-check 核对 j10_sen_idle 和 /dev/j10-seninf。私有节点无法直接供原厂 HAL 枚举。修正工具没有改变启动镜像。

## 如何读差距表

先读 `gaps.md` 和 `gaps.tsv` 的 12 个工作项。它们记录 105 的硬件证据，另有上表中的离线进展。`inventory.md` 说明完整清单的统计方法。`inventory.tsv` 逐路径列出 742 个含 compatible 的节点。`inventory-review.tsv` 将待核对路径归为 438 组。`inventory-no-compat.tsv` 另列 536 条无 compatible 的路径。`inventory-modules.tsv` 排除专用 Wi-Fi 项，因此 106 在表中计 124 个模块。

230 条路径在 105 有设备但没有绑定，旧版 Image 能找到非通用 OF 匹配字段，106 暂无对应模块线索。没有同口径的 4.14 实机总线绑定表。资源、父驱动、共享匹配表和替代实现仍须逐项核查。不能把路径或分组数当作缺少的驱动数。

## 离线复核

源码位于 `/home/lei/cezanne/modules/cezanne`，在 `cezanne-ack6.18` 的 fea3010d67fd 上继续修改。候选产物位于 `/home/lei/cezanne/out/j10-069/all106/v4`。以下命令只使用本地文件。

```sh
cd /home/lei/cezanne/modules/cezanne
bash integrate/host106.sh
```

该脚本核验产物摘要、清单、原厂配置与驱动对照表。`integrate/pack106.py --verify` 从锁定的 105 镜像、原 DTBO 及 8 个变更模块重组并逐字节核对。`integrate/test106.py` 检查 25 种损坏和错配。整包 7,672 项导入 CRC 一致，变更模块 499 项导入没有新增 KMI 例外。原有 bluetooth.ko 仍有 `__skb_tstamp_tx`、`disable_delayed_work`、`ida_find_first_range`、`scm_recv` 四项不在 KMI 清单，当前基线 CRC 匹配。部分模块构建因缺 vmlinux 跳过 BTF。测试日志见 `logs/`。

设备接回后先核对机型、当前版本、分区回读和电池状态。开机验收需要 Android 启动完成、SELinux Enforcing、7 加 118 个模块加载结果及顺序、无新增崩溃与服务重启。再测试触摸、卡托、电量、USB、蓝牙与相机。静态校验无法代替上述实测。
