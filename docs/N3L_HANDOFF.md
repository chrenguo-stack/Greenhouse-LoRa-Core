# N3-L 新对话交接 · 公开链路模拟

更新于 2026-12-12。范围为 [Greenhouse-LoRa-Core](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core) 中可独立复现的主机实验。本分支已完成[SIM-14 综合回归与准入复审](SIM_14.md)。原批处理信道保留作对照，台架准入仍待复审。先核对各 PR 是否已合入 main，再运行全套测试和重放示例。下一阶段只用合成数据和公开参数，暂不开发固件或接入设备。

## 已有成果与边界

- [交接前基线 fd4cdfd](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/fd4cdfdfb31f94467140a0f360ae8bde5b4177ea) 的 [Core model 运行记录](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48945487770) 通过了 6 个单元测试。新对话应重新检查最新提交和 CI。
- [选择函数](../simulator/selection.py) 接收节点名、已合格网关的整数 dBm 快照、当前网关和容差。当前网关仍合格就保持。首次选择或确认失效后，在最强信号的容差范围内按节点与候选名称的稳定摘要选出一个。示例默认容差 3 dB，包含边界。空集合返回 `None`。
- [现有测试](../tests/test_selection.py) 覆盖空集合、明显强者、保持与切换、恢复不抢占、容差和顺序、非法输入。函数没有时钟，也不能判定候选何时失效。若调用方把每次漏收直接当作候选消失，就会绕过保持策略。
- 目标平台为 ESP32-C6 与 EWM22M-400T22S。当前测试仅在主机运行，尚无实板收发、功耗或控制延迟结论。

## 设计取舍

固定部署时，距离近的网关可能仍受遮挡或干扰。先通过双向探测判断能否通信，再用同一窗口的信号强度比较合格候选。强度相近时采用稳定排序，便于复现实验，也不能据此保证负载均衡。

发现期允许多个网关参与，给晚启动的设备留出评估时间。正常业务中每个节点只用一个当前网关，不同节点可以选择不同网关。这样可以减少重复转发和下行冲突。备用网关若休眠，接替可能更慢，后续需要同时记录接替时间和监听能耗。

旧网关恢复时只恢复候选资格。低频复评留作可选对照实验，默认关闭。复评、故障接替和强制回切应分开建模。

## 健康模拟验收用例

在选择函数外维护每个节点与网关之间的状态。输入使用单调虚拟时间、探测轮次、候选名、双向探测结果与信号值。输出至少包含时间、合格集合、当前网关和变化原因。相同输入重复运行应得到相同轨迹，无需真实等待。

先定义发现窗口、连续失败次数、证据过期时间与恢复条件。下表仅用虚构的时间步和阈值写测试，后续可调。各行可独立初始化。假定连续两轮失败才失效，成功一轮清零，恢复需新一轮双向成功。

| 场景 | 合成输入 | 应观察到的结果 |
| --- | --- | --- |
| 分批上电 | 发现窗口为 [0,5)，A 在 0 到达，明显更强的 B 在 4 到达 | 到 5 才首次确定 B，另测恰好在 5 到达的处理顺序 |
| 单次漏收 | 当前 A 在第 6 轮失败，第 7 轮成功 | 保持 A，失败计数清零 |
| 失效接替 | A 在第 6、7 轮连续失败，B 持续合格 | 第 7 轮只发生一次 A 到 B 的切换 |
| 重复与迟到 | 重放第 6 轮失败，或在第 7 轮成功后送达第 6 轮超时 | 同一轮最多计一次，旧超时不覆盖新成功 |
| 恢复 | B 接替后 A 以更强信号重新合格 | 继续使用健康的 B |
| 全部失联 | 所有证据过期，之后仅 A 恢复 | 先返回空，再选择 A。数据暂存由调用方负责 |
| 节点隔离 | 两个节点共享 A，仅其中一个探测失败 | 另一节点的计数与选择保持独立 |

明确同一时刻的事件优先级，测试过期前、恰好过期和过期后三个边界。区分未安排探测与已安排但超时。测试中保留原选择函数行为，并给出一条可复现的切换轨迹。

在仓库根目录使用 Python 3.10 或更高版本运行

```sh
git rev-parse HEAD
python3 -m unittest discover -s tests -v
```

提交时附上分支、提交号、测试结果、未验证假设和 CI 链接。遵守 [开发约定](../AGENTS.md)，仅使用合成数据与公开资料，保持 CI 独立且只读。

## 后续顺序

按 [SIM-01～SIM-14 执行计划](SIMULATION_PLAN.md) 的进度表及验收用例继续。先核对健康模拟 [PR #1](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/1) 和共享信道 [PR #3](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/3) 的合入情况，避免重复开发。

1. 核对 SIM-04 和 SIM-05 的合入状态。用 python3 -m simulator.energy_demo 复现 24 组结果。时间和功率仅为合成输入。
2. 核对 feature/sim-06-transactions 的合入状态。用 python3 -m simulator.transaction_demo 复现事务统计。核对 feature/sim-07-frames 后运行 python3 -m simulator.frame_demo。核对 feature/sim-08-uart 后运行 python3 -m simulator.uart_demo，对照 [SIM-08 轨迹](SIM_08_trace.csv)。仅使用内存事件。
3. 核对 feature/sim-09-capacity 的合入情况。按 [SIM-09 复现说明](SIM_09.md)核对 30 组基线和两个扩展样本，复查[最差节点轨迹](sim09/worst_trace.csv)。
4. 核对 feature/sim-10-review 的合入情况。运行 `python3 -m unittest discover -s tests -p test_review.py -v` 复现四组边界对照。测试通过只表示现象可重现。
5. 核对 feature/sim-11-buffering 的合入情况。运行 `python3 -m simulator.buffering_demo` 核对[过载及 48 小时模拟结果](SIM_11_results.csv)。
6. 核对 feature/sim-12-recovery 的合入情况。运行 `python3 -m simulator.recovery_demo` 对照[恢复轨迹](SIM_12_trace.csv)。
7. 核对 feature/sim-13-authority 的合入情况。运行 `python3 -m simulator.authority_demo` 对照[路径切换轨迹](SIM_13_trace.csv)。
8. 核对 feature/sim-14-review 的合入状态。按[复审记录](SIM_14.md)运行组合测试并核实待合入依赖。建议下一阶段单独建立 CORE-01 分支及 PR，先做主机 C++ 工程和接口，暂不开发固件或接入设备。
