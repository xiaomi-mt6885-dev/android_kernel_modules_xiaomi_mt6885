# Cezanne GT9896 和小米 TouchFeature

test106 保留 GT9896 对 I²C 和中断的唯一管理权。构建时检查原始 `gt9896.c` 摘要，在输出目录的副本应用 `gt9896.patch`。新增的 `j10-touchfeature.ko` 依赖该副本导出的 `j10_gt9896_feature`。两件要配套，先加载 `gt9896.ko`。设备树沿用 test105。

## 接口

- `/dev/xiaomi-touch` 与 4.14 的 `drivers/input/touchscreen/xiaomi/xiaomi_touch.c` 一样用 `_IOC_NR` 区分操作，每次传入、传出 6 个 int。操作号 0 至 6 为设置、当前、默认、最小、最大、全部和复位。全部查询的前四项依次为当前、默认、最小、最大，末两项保留。
- `/sys/class/touch/touch_dev/touch_vendor` 在控制器在线时返回 2。板型、地址 0x5d、PID 9896 和固件 VID 均匹配后才发布控制接口。105 记录的 VID 是 03 01 00 1b。没有在线控制器时请求返回 ENODEV。
- 游戏、抬手阈值、容差、边缘和方向按原厂 `GT9896/goodix_ts_core.c` 的 Yellowstone 编码。寄存器 0x4160 对应五字节 0x0e 命令，含地址共 7 字节，短写或传输失败不提交软件状态。Active 只存状态。
- FOD 仅控制普通触摸帧的上报。状态字必须包含 0x88 且有触点。读取校验和后面的重合面积，报告 ABS_MT_WIDTH_MAJOR 和 BTN_INFO。关闭、解绑和卸载时释放相应宽度和按键。原厂 FOD 状态与查询表分开初始化，查询表初始四项为 0。106 用统一状态，初始报告 -1、-1、-1、100，拒绝范围外的值，100 表示清除。需要用 ROM 服务复核差异。
- IRQ 线程、命令与控制器退出共用一把锁。打开的文件持有独立引用，移除后旧文件无法继续操作。没有新增指纹认证、熄屏手势、OTP、固件更新、AOD 或双击唤醒。

## 离线构建与验收

在 `modules/cezanne` 下执行以下命令。重建时使用独立目录，打包脚本有已核定的模块摘要。

```sh
export GKI="$HOME/cannon/gki-6.18.39"
export TOUCH_OUT="$(mktemp -d)"
bash touchfeature/build.sh
bash touchfeature/test.sh ../../out/j10-069/all106/v4/merged.dtb
```

GCC 与 Clang 在 ASan 和 UBSan 下复用实际暂存 IRQ、ioctl 及原厂编码函数。覆盖 512 组编码、26,112 组 FOD 条件、1 至 10 指、7 种坏帧、8 种写失败及持有文件时解绑。测试无法证明真机总线、HAL 调用权限、休眠恢复或触控手感。

实机先确认普通多点、抬手和锁屏后恢复，再查接口值、切换方向和游戏模式，最后核对 FOD 按下与释放。若普通触摸退化，回退整份 test105 sco-lk。
