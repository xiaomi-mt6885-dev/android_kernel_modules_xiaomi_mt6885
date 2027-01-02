# K30 至尊纪念版 Cezanne • 4.14 与 ACK 6.18.39 实机对照

2027-01-02 在同一台 Cezanne 上从 bt104 升级，Wi-Fi 排除在本次工作外。以 modules 仓库的上级目录为工作目录，源码位于 `modules/cezanne`，产物位于 `out/j10-069/all105`。当前保留的系统是 **sco-lk**。下文均以产物目录为相对路径。

## 实机开机

| 镜像 | Android 完成时首次观察到的 uptime | 结果 |
| --- | --- | --- |
| sco | 55.96 s | 114/116 在场。LK 缩小了共享池与音频区，ADSP 内存驱动返回 -34，IPI 缺前置符号返回 -2 |
| sco-lk | 54.81 s | 116/116 在场，另有 7 个早期模块。123 个加载返回值均为 0，顺序与清单一致。Enforcing，开机动画已停止 |

两个镜像仅相差 j10-adsp-memory.ko。第二版使用 4.14 与 105 实机一致的 LK 布局，10 个共享区占 0x9b5800，保留区大小 0x9c0000。模块在首次开机时先经手动验证，随后重新打包并复测自动加载。第二版 vendor_boot 分区回读 SHA-256 为 0de76a0a739c86f36255b876f1b88ca8b32a42773f658c91b6cdd8a331e1cfed。boot 及 dtbo 与测试前一致。回退文件为 ../bt104/offline-v4/vendor_boot.img，SHA-256 为 5778f05cfceb67dbd89cbfd1ae6d248e0824c0d3979b4832aea7e88e5a5ddfb3。

## 驱动与功能差距

| 方向 | 已验证的最远一步 | 仍缺或待验证 |
| --- | --- | --- |
| 蓝牙 | 两次启动均 ON、STATE_CONNECTED、3 个配对记录、0 次服务崩溃。声卡出现双向 BTCVSD PCM 00-59 | 没有可控耳机测试，未确认 A2DP、通话 SCO、指定设备回连及深睡 |
| GNSS | gps 驱动已绑定，GPSDL 双节点，1 MiB no-map 和四个 DMA 缓冲区，GNSS 服务可见 | ConnInfra 旧路径找不到 GPS EMI 节点，B13/B14 查询缺地址。尚未实测定位 |
| FM | fm 平台绑定，/dev/fm 归 media | 固件加载、调谐、天线及音频输出 |
| NFC | I2C6、6-0028、/dev/nq-nci、NQ HAL 在运行 | 首次解锁前系统 nfc 服务未找到，未刷卡。eSE、P61 仲裁仍缺 |
| 红外、Type-C | PWM0、irtx、consumer_ir 可见。FSA4480 9-0042 读出 ID 0x9 | 红外波形、外设、ACCDET、耳机分型、麦克风及线控。独立 106 候选未合入，固定 Rd 无法识别 Ra/Ra |
| 相机 | 四颗 EEPROM 已绑定，SENINF、主摄及副摄私有诊断节点已注册。主摄 IMX682 V4L2、两路对焦、升降电机仅台架构建 | **CameraService 仍为 0，原厂 4.14 为 7 个设备、3 个普通相机**。缺完整 SENINF 接收、ISP DMA、CCU、HAL、预览拍照、录像和校准 |
| 视频、APU | JPEG 编解码、70 路门控、VCU 双软件队列、VPU 目录读取模块已构建 | VENC/VDEC 电源域、LARB7/8、IOMMU、真实编解码队列、vpud、APUSYS、MDLA、EDMA |
| 音频 | mt6885-mt6359p 声卡、音频 HAL 和 audioserver 运行。双核 ADSP 内存和 IPI、SCP VOW 模块自动加载 | DSP 上电、固件、IRQ、DMA、语音唤醒、HAL。扬声器音量和麦克风本轮未复验 |
| 电源管理 | MT6885T OPP 与四路电压可读。PROC1/SRAM1 为 650/750 mV，PROC2/SRAM2 为 1000/1000 mV | 仍缺受控 CPU/GPU 调频、调压、MCUPM/MCDI、DVFSRC/MMDVFS、FPSGO 和深睡验证。LVTS 仅离线 |
| 电池、充电 | 保留固定 PD096。手动运行设备上原有 GM30 脚本后 cycle_count 为 362。BQ25968 监测和 FGD 部分协议仅离线 | 开机自动恢复失败，fuelgauged 仍重启，GM30 算法及中断不全。未启充电泵和 33 W。电脑 SDP 口仍出现净放电 |
| 媒体内存 | 手动运行设备上原有脚本后两个 mtk_mm 节点为 0440 system:camera | 重启后初值仍为 0600 root。两份 v2 ZIP 只做主机验证，未安装，不能保证自动恢复 |
| 显示、传感器、基带 | 保留 104 模块，SurfaceFlinger 与传感器服务在运行。历史验证见 TEST091、TEST092 和 modem-test | 本轮未重新测屏幕、指纹、马达、传感器动态事件、通话和移动数据。emdlogger、iorapd、vpud、fuelgauged 采样时均为 restarting |

4.14 的 vendor 启动脚本仍会尝试插入旧版 GPS、FM 等模块，因 ABI 不匹配而失败。提前加载的 ACK 模块仍在。旧 DRM 客户端邮箱 7/8/9 返回 -517 的三次调用栈在 104 已存在，本轮未消除。

## 对照和验证文件

- bindings.tsv 比较 platform、I2C、SPI、SPMI 的设备绑定，从 112 条到 126 条，新增 14 条，无原绑定丢失。含同一驱动的多颗设备。
- coverage.tsv 记录 4.14 实机 DT、104 与 105 的静态合并 DT、两次系统总线快照和模块别名。LK 会修改静态树。742 个启用路径含父驱动、资源和逻辑节点，不能按缺失模块统计。config.tsv 对照 264 项同名配置，外置模块可能没有同名选项。
- acceptance.log、device/lk/boot.log、device/lk/after.txt、device/lk/nodes.txt、device/lk/health.txt 和 device/lk/after-hooks.txt 为第二版验收。host-tests-lk.log 和 pack-tests-lk.log 为主机回归，包含六个镜像、15 个拒绝样例。sco-lk 是最终测试版，其他目录仅作对照。
- bench-only.zip 只用于后续开发，不要放入启动清单或批量加载。主摄、马达、VCM、电源、热管理、媒体门控和 DMA 等模块均需按各自 README 检查前置条件。
