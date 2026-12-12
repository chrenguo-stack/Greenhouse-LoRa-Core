# N3-L 无板模拟执行计划

2026-12-12 · 公开主机实验 · 基线 [335cf08](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/335cf08)

本计划把[验证路线](architecture.md)拆成十个初始阶段，随后按评审结果补充验证。先回答“为什么丢、能否恢复、代价多大”，再决定哪些假设值得上台架验证。所有数值均为可调整的合成测试条件。本文不授权设备访问、无线发射或固件开发。

## 进度与依赖

| 阶段 | 依赖 | 交付物 | 本次交接进度 |
| --- | --- | --- | --- |
| SIM-01 稳定选择 | 无 | 纯函数、候选快照和测试 | 已合入，[6 项测试](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48945487770) |
| SIM-02 健康与接替 | 01 | 逐节点虚拟时钟、探测轨迹 | [PR #1](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/1) 待合并，[19 项累计测试](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48958549110) |
| SIM-03 并发上报 | 独立的固定接收端 | 共享信道、碰撞、有限重试和对照实验 | [PR #3](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/3) 待合并，[20 项分支测试](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48960743513) |
| SIM-04 监听策略 | 02、03 | 常听、周期监听和唤醒事件 | [PR #4](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/4) 待合并，[48 项测试](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48962290965) |
| SIM-05 时间与能源 | 03、04 | 分状态时长、能量积分、策略比较 | [PR #5](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/5) 待合并，[62 项测试](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48963099390) |
| SIM-06 双向事务 | 02、03、04 | 请求、确认、超时和幂等模型 | [PR #6](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/6) 待合并，[83 项测试](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48963764068) |
| SIM-07 帧与去重 | 06 的逻辑消息 | 版本化字节格式、正反测试向量 | [PR #7](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/7) 待合并，[101 项测试](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48965739632) |
| SIM-08 模拟串口 | 07 | 虚拟字节流、忙状态与故障注入 | [PR #8](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/8) 待合并，[123 项测试](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48966379478) |
| SIM-09 容量与稳定性 | 01～08 | 多节点长时回放、指标表、失败样例 | [PR #9](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/9) 待合并，[135 项测试](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48967795519) |
| SIM-10 准入评审 | 09 | 证据索引、风险与待测清单 | [PR #10](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/10) 待合并，[139 项测试](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48970040700) |
| SIM-11 有界队列 | 03、04、08～10 | 过载保护、暂存与错峰补发 | [PR #11](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/11) 待合并，[154 项测试](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48985768120) |
| SIM-12 重启幂等 | 06、07、10 | 执行记录、故障注入和原编号查询 | [PR #12](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/12) 待合并，[162 项测试](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48986224541) |
| SIM-13 多网关一致性 | 02、06、10、12 | 节点选路、旧路径失效、重启与回切 | [PR #13](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/13) 待合并，[171 项测试](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48986748042) |
| SIM-14 综合复审 | 01～13 | 组合回归、风险复审与核心接口规划 | [建议进入主机 CORE-01](SIM_14.md) |

按编号推进。SIM-03 的接收端持续监听，链路碰撞本身不产生 SIM-02 探测超时。SIM-04 再组合两者，显式区分未监听、碰撞、未探测和已安排探测超时。用[公开 PR 列表](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pulls?q=is%3Apr)核对实时进度，测试通过与合入分开记录。

### 2026-12-12 交接记录

- SIM-02 分支 feature/n3l-link-health（46e07ee）与 SIM-03 分支 feature/sim-03-shared-channel（6f5d4f1）分别从同一 main 基线开发，两者共享 6 项原始测试。临时组合运行 33 项通过，分支测试数不能直接相加。
- [SIM-03 实验记录](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/blob/6f5d4f17f9e00e39e7e7bf97dcbd93f59ad83eaa/docs/SIM_03.md)中，30 条合成消息在同步无重试、固定重试、分散退避和错峰无重试下分别送达 0、0、10、30 条。该对照未包含睡眠、时钟漂移或外界干扰。
- SIM-04 分支 feature/sim-04-listening 组合以上依赖，逐次核对四组常听基线。[24 组实验](SIM_04.md)记录消息送达、节点覆盖和接替耗时。相同监听时长下，错峰上报时固定与轮换各送达 20/30，分别覆盖 4 和 6 个节点。
- SIM-05 分支 feature/sim-05-energy 基于 9e40447。复用 24 组轨迹，核对 152 条设备记录，分别给出[合成能耗、送达和接替结果](SIM_05.md)。实测功率与时间参数仍待取得。
- SIM-06 分支 feature/sim-06-transactions 基于 211c806。重放 [605 条双向事务](SIM_06.md)，出现 3 个未知结果，其中 1 个实际已执行。另测 625 个方向组合。只验证单次运行期间的逻辑幂等。
- SIM-07 分支 feature/sim-07-frames 基于 3fc58df。验证[完整帧和去重](SIM_07.md)，含 5 个合法与 16 个拒绝向量，往返 1200 条 SIM-06 消息。CRC 仅校验完整性。
- SIM-08 分支 feature/sim-08-uart 基于 5d455d7。用同一批向量验证[串口拆分与恢复](SIM_08.md)，每路接收残留有界，持续忙时队列独立截止。仅模拟内存事件。
- SIM-09 分支 feature/sim-09-capacity 基于 565738f。[30 组 24 小时虚拟实验](SIM_09.md)共生成 457,920 条，另对两个选定样本延长至 7 天和 30 天。保留最差节点全天轨迹。
- SIM-10 分支 feature/sim-10-review 基于 145990c。已[核对前九个阶段并重放四组边界用例](SIM_10.md)。无线积压无上限，建议先在独立分支验证有界排队与断连暂存，再复审台架准入。

- SIM-11 分支 feature/sim-11-buffering 基于 9a1e61a。已完成[过载和跨午夜断连对照](SIM_11.md)，保留原始信道。后续建议依次验证重启幂等、多网关状态一致性及综合回归。

- SIM-12 分支 feature/sim-12-recovery 基于 8f942b1。完成[六组重放和五个进程中断点验证](SIM_12.md)，未决状态停止自动重做。下一项建议验证多网关状态一致性。

- SIM-13 分支 feature/sim-13-authority 基于 fb46576。已重放[多网关分歧、切换和重启](SIM_13.md)。下一项建议 SIM-14 综合回归与准入复审。

- SIM-14 分支 feature/sim-14-review 基于 0e518cf，复核 17 份 CSV，增加 6 项组合测试。先校验路径再更新去重窗口。建议按 [CORE-01～05 规划](SIM_14.md#后续开发建议)推进主机开发，实板仍暂缓。

## 逐阶段验收

### SIM-01 和 SIM-02 · 选路与接替

1. 对空集、明显强者、3 dB 临界值和候选乱序重放选择。空集返回空，健康路径保持，同一输入排列得到同一选择。
2. 重放[交接用例](N3L_HANDOFF.md)。默认发现窗口 [0,5)，第 6 轮单次超时保持，第 7 轮再次超时只切换一次。旧结果不覆盖新成功，原网关恢复不抢占。过期前、到期和过期后分别断言，另一个节点的计数不得变化。

### SIM-03 · 并发上报、碰撞与有限重试

- 输入为节点、消息编号、就绪时刻、每次串口及空中时长。先固定一个接收端、一条信道，不加入休眠和真实射频参数。每节点按就绪时间排队，同刻按编号排序。
- 两个节点各占空中 4 步。起点为 0 和 4 时两条均成功，改为 0 和 3 时两条均碰撞。再测同起点、部分重叠、包含和三帧连锁。仅串口重叠不得产生碰撞。
- 默认不重试。仅在模拟器提供失败反馈的对照组中启用有限退避。对比无重试、同步重试和分散退避，保留同一批输入、种子和重试上限。每次重试均重新参与信道竞争。
- 输出逐次轨迹和逐消息终态。校验每条消息尝试数 ≤ 1 + 上限，成功数 + 放弃数 = 输入数。总耗时拆分为排队、串口、空中和退避，重放及打乱输入的结果一致。报告送达率、碰撞次数、额外尝试数和延迟，禁止仅报成功样例。

### SIM-04 · 休眠与唤醒

用同一组上报分别回放常听、固定周期监听和错峰唤醒。测试恰好开窗、恰好关窗、跨窗首帧、唤醒延迟、备用休眠和全失联。记录每种原因的漏收数、监听时长、失去路径到首次恢复送达的时间。没有恢复时明确标为未恢复。常听单网关应复现 SIM-03 基线。

### SIM-05 · 时间与能源

明确字节数、串口帧位数、波特率和空中时长来源。按每台设备的发送、接收、空闲和睡眠区间积分，报告秒、焦耳及 Wh。用恒定 1 W 持续 3600 s 校验 1 Wh，所有互斥状态时长之和等于观察时长。对比 SIM-04 各组的送达率、接替时间和能耗，单列参数来源及误差。

### SIM-06 · 双向事务

使用逻辑命令编号注入请求丢失、确认丢失、重复、过期、网关接替后旧确认迟到。每个有效命令最多执行一次，过期命令执行零次，未知结果单列。分别报告正常与故障路径的样本数、超时数和成功往返延迟 p50/p95/p99，注明分位算法。

### SIM-07 · 帧格式与去重

记录字段宽度、字节序、长度上限、版本、启动会话和序号。合法向量编码后逐字节匹配并可往返。截断、超长、未知版本、完整性破坏均拒绝且不更新状态。跨网关重复帧只交付一次，验证重启与序号边界。明确完整性检查与身份认证各自覆盖范围。

### SIM-08 · 模拟 UART 和忙状态

对同一帧遍历全部拆分点并测试多帧粘连、噪声、超时、持续忙和恢复。输出帧顺序与完整流一致，缓冲区有上限，错误后下一合法帧可恢复，持续忙时按配置截止并允许其他队列继续。仅使用内存事件，不打开系统串口。

### SIM-09 · 容量与长时稳定性

以 1、5、10、19 个发送端加 1 个网关为对照，另测 18 个发送端加 2 个网关。至少三个固定种子，各回放 24 个虚拟小时，比较同步与错峰，注入网关离线和恢复。逐节点汇总送达率、重试、延迟分位、最大队列、断连区间和能耗。消息总数守恒，重复执行和并行活动路径均为零。保留最差轨迹。性能门槛待测量校准，跑完不代表实际容量达标。

### SIM-10 · 评审

逐条列出前九阶段的提交、复现命令、CI、未覆盖假设和失败重放。缺少证据或存在未解释的重复执行、无界队列、双活动路径时列为阻塞。输出可进入台架讨论或需返工的建议，列明实测所需设备、对照与停止条件。实板工作另行决定。

### SIM-11 · 有界无线队列与断连恢复

按 [SIM-11 实验合同](SIM_11.md)验证在服计入上限，逐编号核对替换、拒绝、过期、无线失败、送达及期末存量。对照持续过载、恢复再断连和跨午夜补发。验证其他节点可独立推进，保留 SIM-10 原始反例。

### SIM-12 · 重启恢复与幂等

按 [SIM-12 合同](SIM_12.md)在准备、动作、完成提交前后注入中断。丢确认后跨网关重试须返回已保存的原回执，未决不能伪造成功或再次执行。核对容量、过期、冲突和重启后编号复用。

### SIM-13 · 多网关状态与路径失效

按 [SIM-13 合同](SIM_13.md)注入通知乱序、失联、回切和重启。每个时刻至多一个网关可提交有效业务。旧版本请求和回执不能在同名网关回切后重新有效，跨路径重试仍须遵守执行记录。

### SIM-14 · 综合复审

核对前十三阶段回归、归档与 CI，复审 SIM-10 风险，验证字节流、路径、去重、重启和补发接口组合。分别记录主机开发和实板准入结论。

## 每个阶段如何交付

1. 核对 main 和依赖 PR，独立分支、独立 PR。先写输入合同、失败用例和预期轨迹，再实现。待合并依赖用临时组合测试并注明提交号。
2. 在仓库根目录用 Python 3.10+ 和标准库执行 `python3 -m unittest discover -s tests -v` 和 `git diff --check`。用合成数据重放示例，检查新增文件、提交历史及输出是否适合公开。
3. PR 标题写阶段号，正文写基线、变更、复现命令、输入、结果、限制及下一项任务。CI 绑定实际提交。阶段交接时记录 PR、提交和检查链接。异常应保留最小复现，不能用改阈值代替解释。
