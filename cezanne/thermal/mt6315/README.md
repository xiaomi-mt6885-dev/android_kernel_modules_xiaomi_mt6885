# Cezanne MT6315 温度状态和热中断消费端

仅限离线台架。目标为 MT6885 的 SPMI 从机 6 和 7。没有加入启动清单，也没有自动加载别名。尚未在设备上加载。现有 test105 缺少两个父中断域，不能在该版本启用中断监听。

## 资源归属

|节点|4.14 与 test105 的设备树|test105|
|---|---|---|
|SPMI 0-06、0-07|mt6315@6、mt6315@7|mtk-spmi-pmic 持有两个 regmap，芯片 ID 均为 0x15|
|mt6315_6_regulator、mt6315_7_regulator|温度子 IRQ 的父节点，上游为 /pinctrl 的 EINT 1、167|mt6315-regulator 已绑定电压轨，未实现 4.14 的子中断域|
|/mt6315_them_intr|0/1 和 3/4 是两个域各自的 hwirq 4/5，类型为上升沿。2/5 是 RCS0|平台设备无驱动绑定|

4.14 的 `stock/drivers/regulator/mt6315-regulator.c` 在 mt6315_irq_init 中注册子中断域，处理父 IRQ、寄存器使能和写一清除。test105 使用的 `modules/kernel_device_modules-6.12/drivers/regulator/mt6315-regulator.c` 未包含该路径，已打包的调压器也没有导入 IRQ 符号。其上级 `drivers/mfd/mtk-spmi-pmic.c` 对 MT6315 选择 common_data，num_pmic_irqs 为零。模块不直接申请 EINT，不占用 RCS 或过流位，不修改调压、保护机制、热阈值、限频策略或唤醒位。

## 两种模式

默认仅在读取 `/sys/module/j10_mt6315/parameters/status` 时采样。模块先验证机型与六项中断描述，再按从机核实调压驱动和 PMIC 驱动的绑定。借用 SPMI 设备自身的 regmap 时持有其设备锁，不缓存指针，不同时持有两把供应者锁。每颗芯片读取 SWCID 高字节 0x0b，确认 0x15 后读取 0x187、0x18a、0x18d、0x18e，分别对应 enable、mask、pending、raw。两路均成功才输出。back110 和 over125 分别为 raw 的第 4、5 位。寄存器按序采样，不能据此推算连续温度、实际 IRQ 次数或是否发生过热保护。domain 仅表示查到对应节点的 IRQ 域。默认模式不绑定平台设备，不申请 IRQ。

可选 `listen` 仅用于两个调压器都已提供子中断域的后续台架。监听端要求两个供应者均已绑定，建立受管设备链接，核验每路 IRQ 的域、编号和触发方式。如果温度位已经使能、挂起或屏蔽，拒绝接管。四个独占线程 IRQ 全部申请成功后才使能两路高温通知。高温到达后切换至降温通知，降温后切回，两路独立计数。平台设备的 events 只读属性提供统计。退出时先停止切换并禁用已使能的两路，再由 devres 回收线程。此模式通过 IRQ 核心间接改变父驱动管理的中断使能，绝不能当作纯只读操作。

缺失的父中断域、父 EINT 归属、PMIC 清除和休眠恢复仍须单独验收。未来若补父驱动，要避免复用 4.14 初始化时全字节清零的逻辑，防止影响同一寄存器内的过流与 RCS 通知。应先用模拟事件验证父域分发、同步、撤销与故障恢复，不通过人为加热设备验证。

## 复现

从此目录运行 `./build.sh`、`./test.sh`。默认输出到 `out/j10-069/all106/thermal`，可用 J10_MT6315_OUT 重定向。GKI_ROOT 默认指向 ~/cannon/gki-6.18.39。独立构建使用 W=1、导入白名单、GKI ABI 和 modversions 校验。test.sh 依赖 GCC、Clang、Python 3、fdtget、cpio、LLVM 和项目保留的 4.14 源码、test105 镜像与总线快照。

- check.py 比对两版设备树、原厂寄存器定义、105 总线链接和打包镜像内两份提供者模块。
- test.c 用真实消费端代码和模拟内核接口覆盖双芯片 256 组原始字节、8 个设备树异常、10 个读取故障、8 个所有权错误以及 15 个中断模式拒绝场景。GCC 和 Clang 各以 UBSan 运行 32768 次事件，对照 4.14 的四个原始处理函数，额外检查延迟到达、重复通知和卸载。
- 这些测试没有真实 SPMI 传输、IRQ 并发、温度变化或休眠。test105 镜像校验依赖固定摘要和对应的 out/ko 副本。
