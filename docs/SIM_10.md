# SIM-10 · N3-L 主机模拟准入评审

**结论为先返工主机模型，暂缓台架准入。** 2026-12-12 复核了九个阶段的提交，历史测试和重放结果均可复现。阻塞项是通用无线发送队列没有容量上限。断连后如何暂存也尚未接到端到端模型。建议先在公开仓库完成有界排队和断连补发实验，再复审。保留原有错峰、故障接替与帧解析实验作为回归基线。

本次只检查合成输入。没有接入硬件、构建固件或确认现场性能。PR #1～#9 在核对时均为开放状态，main 停在 335cf08。以下评审针对包含上述依赖的 SIM-09 分支，未将分支上的成果视作已经合入。

## 九阶段证据索引

逐个比对 GitHub Actions 的完整 head SHA、运行结论和远端分支。下表的 CI 全部成功。测试数来自本次用 Python 3.12.14 分别导出对应提交并在独立目录运行的结果。各版本共享大量用例，不能把测试数相加。

| 阶段 | 提交与来源 | CI 与本地测试数 | 在该提交重放失败或边界用例 | 已验证的现象和仍未覆盖的假设 |
| --- | --- | --- | --- | --- |
| SIM-01 稳定选择 | [fd4cdfd](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/fd4cdfdfb31f94467140a0f360ae8bde5b4177ea) main | [通过](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48945487770) · 6 | `python3 -m unittest discover -s tests -p test_selection.py -v` | 空候选返回空。3 dB 边界可入选，4 dB 被排除。调用方负责资格与身份，摘要排序不保证均衡。 |
| SIM-02 健康与接替 | [46e07ee](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/46e07ee521e153f6fa1e945616fc2186ca4603d7) [#1](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/1) | [通过](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48958549110) · 19 | `python3 -m unittest discover -s tests -p test_health.py -v` | 第 6 轮保持 A，第 7 轮转 B，第 8 轮 A 恢复不抢占。注入的探测已知成功或超时，未测真实双向探测代价。 |
| SIM-03 共享信道 | [6f5d4f1](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/6f5d4f17f9e00e39e7e7bf97dcbd93f59ad83eaa) [#3](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/3) | [通过](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48960743513) · 20 | `python3 -m unittest discover -s tests -p test_channel.py -v` | 同步固定重试 60 次仍送达 0/30，错峰 30/30。即时失败反馈、无捕获效应、无缓存上限。 |
| SIM-04 监听 | [9e40447](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/9e4044778a20198c53422d4c5a7dd6a8da48f622) [#4](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/4) | [通过](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48962290965) · 48 | `python3 -m unittest discover -s tests -p test_listening.py -v` | handoff 的 too_short 在观察期内未恢复，常听 2 步后恢复。未测时钟漂移、实际唤醒首帧。 |
| SIM-05 能量 | [211c806](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/211c80672cce122222de77cbda7795dd87beb6aa) [#5](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/5) | [通过](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48963099390) · 62 | `python3 -m unittest discover -s tests -p test_energy.py -v` | 1 W 持续 3600 秒等于 1 Wh，拒绝超出观察期的发送记录。短窗实验耗能较低但接替未恢复，功率与空中时长均待测。 |
| SIM-06 事务 | [3fc58df](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/3fc58dfc476decd030fd91087acbdc13afb74891) [#6](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/6) | [通过](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48963764068) · 83 | `python3 -m unittest discover -s tests -p test_transactions.py -v` | 605 条中 3 条结果未知，其中 1 条已执行。共享账本时无重复执行，掉电一致性未覆盖。 |
| SIM-07 帧与去重 | [5d455d7](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/5d455d71f76d1d3ec83726b773f4b740c8d52321) [#7](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/7) | [通过](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48965739632) · 101 | `python3 -m unittest discover -s tests -p test_frames.py -v` | 5 个正向与 16 个拒绝向量。未登记会话被拒绝，跨网关原帧副本只交付一次。CRC 无法证明身份，启动会话依赖可信登记。 |
| SIM-08 模拟串口 | [565738f](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/565738f3a7f592ad6edfb5213ad26255f762a4a3) [#8](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/8) | [通过](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48966379478) · 123 | `python3 -m unittest discover -s tests -p test_uart.py -v` | 第 2 步队满拒绝 3，第 4、5 步消息 1、2 超时，另一路继续发送。未测引脚、电平与真实串口时序。 |
| SIM-09 容量 | [145990c](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/145990c6dddb693d0855b41af8dc420e7be9bef1) [#9](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/9) | [通过](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48967795519) · 135 | `python3 -m unittest discover -s tests -p test_capacity.py -v` | 19+1 同步种子 61 的 n03 首条三次碰撞，720 号本地超时。命令与探测旁路不占信道，跨日积压未验证。 |

[执行计划 PR #2](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/2) 单独维护前期计划，其 [1a4072e](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/1a4072e10f624760909ece51ee0f4e7add7e6f15) 的 [CI](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48960826305) 同样通过。后续阶段对计划的修订随各自 PR 提交。

### 复现历史与归档

在包含完整历史的仓库根目录用 Python 3.10+ 和标准库运行。以下命令使用新建的临时目录，不切换工作分支。表中单文件测试用于定位现象，下面的 discover 运行各历史版本的完整测试集。

```sh
set -e
scratch=$(mktemp -d)
for rev in fd4cdfd 46e07ee 6f5d4f1 9e40447 211c806 3fc58df 5d455d7 565738f 145990c
do
    git rev-parse "$rev"
    mkdir "$scratch/$rev"
    git archive "$rev" | tar -x -C "$scratch/$rev"
    (cd "$scratch/$rev" && python3 -m unittest discover -s tests -v)
done
```

在 SIM-10 分支从根目录重放。SIM-01 和 SIM-02 的逐项检查见表及[接替轨迹](architecture.md#重放接替)。

```sh
set -e
out=$(mktemp -d)
python3 -m simulator.uplink_demo
python3 -m simulator.listening_demo
python3 -m simulator.energy_demo > "$out/energy.csv"
cmp docs/SIM_05_results.csv "$out/energy.csv"
python3 -m simulator.transaction_demo > "$out/transactions.csv"
cmp docs/SIM_06_results.csv "$out/transactions.csv"
python3 -m simulator.transaction_demo --trace | grep '^all_acks_lost,'
python3 -m simulator.frame_demo
python3 -m simulator.uart_demo > "$out/uart.csv"
cmp docs/SIM_08_trace.csv "$out/uart.csv"
python3 -m simulator.capacity_demo --output "$out/sim09"
python3 -m simulator.capacity_demo --output "$out/sim09" --extended-seed 61
diff -ru docs/sim09 "$out/sim09"
python3 -m unittest discover -s tests -p test_review.py -v
```

本次 [SIM-05](SIM_05_results.csv)、[SIM-06](SIM_06_results.csv)、[SIM-08](SIM_08_trace.csv) 三份 CSV，以及 [SIM-09](sim09) 的十份 CSV 均与各自归档逐字节一致。SIM-09 的 30 组基线共 457,920 条，388,251 条送达，69,669 条未送达。19+1 三种子合并送达率由同步 59.8392% 提升到错峰 99.2312%。18+2 错峰 99.8457%，与 19+1 同时改变了节点数和故障次数，不能据此单独量化冗余收益。7 天和 30 天只复跑了[两个选定场景](SIM_09.md#扩展观察)。历史 CI 和本地完整扩展重放是两份独立证据。

## 四组边界对照

评审基线为 SIM-09 的 145990c。按[执行计划](SIMULATION_PLAN.md)核对九个历史版本和对应 CI。证据缺失、无线积压无界、未解释的重复执行或双活动路径均阻塞准入。用以下四个反例检查模型边界，不改动原有参数、代码和历史结果。测试通过表示复现了现象。消除风险后，应改用修复后的验收条件，并保留本次基线供对照。

| 对照 | 最小输入 | 预期观察 |
| --- | --- | --- |
| 负载与服务速率 | 单节点每步产生一条，串口 2 步、空中 4 步，无碰撞、无重试。对比每 6 步产生一条 | 在第 60、600 步结算完成事件后，过载组仍有 50、500 条未完成，平衡组均为 0 |
| 断连与暂存 | 第 10 步前无路径，第 10 步恢复。第 0 步生成一条，最多重试两次，另发一条恢复后对照 | 第一条在第 3 步耗尽尝试，恢复后只有第二条送达 |
| 回执丢失与执行记录 | 同一有效命令丢回执，先保留账本重试，再用相同首次条件模拟两次调用间丢失账本 | 保留账本时总执行 1 次，丢失账本时总执行 2 次 |
| 选路权威 | 同一节点的两个独立观察者各自只看到一个不同的合格网关 | 同一 Network 拒绝重复路由，拆开的两个视图各自通过检查却在同一时刻选出 A 和 B |

## 风险及解除条件

以上四组[复现测试](../tests/test_review.py)全部得到预期结果。以下区分本次阻塞、缺少的调用方行为和超出原模型假设的风险。

### 1. 阻塞准入 · 无线积压缺少硬上限

[信道模型](../simulator/channel.py)接收有限批次，按节点排队到全部结算。没有等待数量上限、满队列处理或等待截止。对照实验只计已经就绪且尚未完成的消息，含正在服务的一条，排除未来输入。每 6 步到达 6 条而只能完成 1 条，经过 k 个这样的周期就剩 5k 条。停止输入后最终全部送达，单看最终送达率会漏掉持续增长的积压。

[SIM-08 的 TxQueue](../simulator/uart.py)只限制本地等待。SIM-09 无线队列峰值 2 是特定流量的观测。单条最长服务为 3 × (2 + 4) + 2 × 131 = 280 步，即 7 秒，远短于 60 秒周期。中午解除忙状态后两条相继交出，最迟 14 秒内清空，距下一条生成约 55 秒。延长该负载无法证明过载下仍有界。

**建议优先返工。** 保留原始批处理模型作对照，另在本地交出至无线服务之间显式设置每节点容量和等待截止。先确定在服消息是否占位、队满时拒绝或替换的策略及计数口径。重放容量前一条、恰好满、再来一条、持续超载、解除后排空、跨午夜和另一节点并发。验收要求全程不超配置上限，每个编号只有一个终态或仍在队列中，拒绝、替换、超时与无线失败分别入账。不得靠增大容量直至此次样本不再溢出来结案。

### 2. 断连暂存 · 调用方尚未接入

[架构约定](architecture.md#范围)将无路径时的暂存交给调用方。现有 SIM-09 在无路径时仍消耗无线尝试，耗尽后计入未送达。测试把恢复放在第 10 步，早先的三次失败均已结束。新消息能送达，旧消息不会自行回来。因此本次没有证明离线数据最终可达，也没有把所有未送达都归因于断连。

建议与队列返工一起明确暂存量、有效期、覆盖顺序、恢复后的补发节奏和新消息优先级。对照短时断连、超过有效期、暂存已满、恢复再断连。按原编号核对生成、送达、终止丢弃和期末存量，确保补发不会形成同步洪峰。容量和期限数值留待业务与资源预算确定。

### 3. 结果未知 · 跨重启幂等缺少证据

[双向事务](../simulator/transactions.py)中的 all_acks_lost 在第 7 步执行，第 28 步命中缓存，第 47 步仍以未知结束。独立反例使用默认 6 步超时，首次执行在第 7 步，账本丢失后第 14 步会再次执行。两个实验的时间参数不同。原模型假定共享账本一直存在，因此原 605 条结果与反例相容。

涉及控制动作前，需设计有限容量的执行记录、原编号查询和重启恢复规则，验证写入前后丢失状态、迟到确认与有效期边界。状态不明时保留 unknown，不能换编号重复触发。当前测试只修改内存记录，未验证真实动作与记录的原子性。

### 4. 单路径 · 只在同一权威视图内成立

[路由模型](../simulator/listening.py)为每节点维护一条时间线，拒绝同一节点注册两次。两个彼此独立的观察者若分别只有 A 或 B 的资格证据，均能通过单条时间线检查，却给出不同选择。该反例没有观察到原模拟器同时发出两份业务。它说明本地检查无法证明多个独立决策者一致。

延续由节点决定当前路径的方案。涉及独立网关下行前，须明确谁能发起业务、旧选择何时失效，以及如何拒绝过时的下行。用旧状态迟到、切换后回切、两端失联再恢复作对照，核对同一节点同一时刻至多一条有效业务路径。探测副本与业务执行分开统计。

## 后续台架验证提纲

以下用于准备评审，须在阻塞项解除、范围另行确认后执行。设备清单为建议，未确定采购、引脚、频段或实测门槛。

| 要核实的问题 | 最小设备与对照 | 记录与停止条件 |
| --- | --- | --- |
| 串口传输和忙状态 | 两套目标控制器与 UART 模组、限流供电、逻辑分析仪。分别测空闲、短忙、持续忙、恢复 | 同步记录 UART、AUX、交出与接收时间。供电、电平、接口或天线条件未确认时不开始。超限、异常发热或反复复位时立即停止 |
| 接替与睡眠 | 一个发送端、两个候选网关和共同时间基准。对比常听、周期监听、主路径中断、原路径恢复 | 分开记失效判定、完成切换、首次成功及漏收。发现双活动路径、旧回执改变终态或重复执行即停止该组，保留前后轨迹 |
| 容量与补发 | 至少两个发送端和一个网关起步。固定发送端数、输入和故障日程，分别只改变同步方式或网关数量 | 逐编号记录送达率、p50/p95/p99、队列峰值、重试和丢弃。账目不平、越界或恢复后不能排空则停止扩容 |
| 能耗与时序 | 电流分析仪、稳定供电和时间标记。对比睡眠、唤醒、串口、收发及退避 | 分状态测时和积分，报告误差与供电条件。饱和、漏采或时间基准不一致时作废该轮，不能直接套用合成功率 |

所有无线实验开始前确认适用法规、许可条件与受控环境。仅用合成编号和无副作用的测试消息。每轮保存硬件版本、配置、时间基准、原始轨迹和停止原因。真实功耗、合法配置下的空中时间、唤醒延迟及环境干扰尚无测量依据，暂不设数值通过率或续航承诺。
