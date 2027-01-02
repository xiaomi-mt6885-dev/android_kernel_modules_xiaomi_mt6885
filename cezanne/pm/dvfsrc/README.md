# Cezanne MT6885 DVFSRC v3 档位观测

本模块为离线候选，未装入 test106 或接触手机。复现时从该目录运行以下命令。输出在 out/j10-069/all106/dvfsrc。

    GKI=/home/lei/cannon/gki-6.18.39 bash build.sh
    bash test.sh

只绑定 J10 原有的 /dvfsrc@10012000，独占第一段 4 KiB。与 SPM 重叠的第二段不映射。探测不读取 DVFSRC，只有管理员读取设备 status 属性时才查询 4.14 的 SPM VCOREFS 固件状态命令 5，要求返回 1，同时检查 TOPCKGEN 和 INFRACFG_AO 门控。驱动不启用时钟、不初始化固件、不投票、不申请 IRQ、不写寄存器。系统挂起和解绑由设备锁与状态位保护。此候选独占平台节点，未来完整控制器接入前须移除。

表项来自 pm/mmopp/constraints.h。采样按 4.14 的 CURRENT_LEVEL 单置位索引解释 0 至 21 档，0 最快。验证当前档位标签，拒绝未启用、强制、目标非零、无效档位、两次采样不一致或记录指针及记录内容变化。成功输出 level、opp、vcore_opp、ddr_opp。数值为控制器报告的档位，实测电压、DDR 频率和调频能力需独立验证。6.12 的 mtk-dvfsrc.c 对 mt6885 使用反向 gear 表，不能直接套用其索引。

离线测试从 4.14 的 helio-dvfsrc-ip-v2.c、helio-dvfsrc-opp-mt6885.c、helio-dvfsrc-mt6885.c 提取读取函数、22 档和 11 对标签，复用 mtk_dvfsrc_reg_v2.h。GCC 和 Clang 分别用 ASan/UBSan 跑全 22 位掩码、8 个记录槽、撕裂样本和状态错误。三份 GKI CRC 表及导入白名单核对通过。构建环境缺少 vmlinux，未生成 BTF。

实机固件回应、门控和总线可达性未验证。门控查询无法代替时钟持有，短暂变化后恢复原值或历史环形缓冲区回绕也可能漏检。保留只读台架用途，不加入开机加载清单。
