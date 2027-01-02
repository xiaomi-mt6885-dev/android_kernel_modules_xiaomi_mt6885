# MT6885 SSPM v2 共享内存和 mailbox 3

`j10-sspm.ko` 是 Cezanne 的独立只读候选。未放入 test106。驱动绑定 `/sspm@10400000`，将占用该设备和 mailbox 3 的 base 资源，不能和完整 SSPM 控制器同时绑定。

## 核对范围

检查 4.14 和合并设备树的 17 段寄存器与 6 条 IRQ。只映射 0x10480000 的 0x100 字节，不申请 IRQ 或写入寄存器。TOPCKGEN 0x90 和 INFRA 0xac、0xc8 用于采样前、中、后的时钟检查。检查无法阻止外部在两次读之间关钟。未确认时钟归属前保持手动台架测试。

`/reserved-memory/reserve-memory-sspm_share` 必须是 no-map、长度 0x910000、64 KiB 对齐的独立预留区。运行时查询分配结果。按 4.14 配置拆为 platform、pwrap、pmic、upd、qos、swpm、met、smi、gpu 九段，共 0x90f000，剩余 0x1000。test105 的实例基址 0x9f1f0000 仅供复核。固件的另一块 1 MiB 预留区不能代替该池。模块不会映射池内数据。

## 观察接口

绑定后在 `/sys/bus/platform/devices/10400000.sspm/` 下提供仅管理员可读的两个属性。

- `regions` 输出每段相对偏移和长度。
- `snapshot` 两次采集 MCDI 槽 7 至 14、17 以及时间同步槽 20 至 23。读取时避开解绑和挂起。若两次不一致、时间头冲突或门控不满足，丢弃读数。全零、越界掩码和非法状态返回 ENODATA。非零数据也可能过期。AP_READY 是共享槽位的值，不能证明固件已经响应。

没有发起 IPI、写入时间戳、改变电源或启用 MCDI。深睡还需核实固件版本、握手、超时恢复、唤醒源及实际驻留。

## 复现

在 `modules/cezanne` 执行。需要本地 4.14 源码、备份和准备好的 GKI 输出。

```sh
export GKI="$HOME/cannon/gki-6.18.39"
export SSPM_OUT="$(mktemp -d)"
bash pm/sspm/build.sh
bash pm/sspm/test.sh ../../out/j10-069/all106/v4/merged.dtb
```

构建脚本比对三份 Module.symvers 和 KMI。主机测试抽取原厂的共享区表、MCDI 槽位和时间戳写函数。GCC 和 Clang 分别测试 65,536 组写入、26 个读冲突位置、15 种时间头不匹配、3 个时钟读取故障、全零及非法状态、69 处设备树变异和内存边界。
