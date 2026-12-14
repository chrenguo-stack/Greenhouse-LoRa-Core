# DESIGN-06 · Q-V1.2 无板收口复审（Antigravity 独立分支）

2026-12-14 · [里程碑出口](N3L_MILESTONES.md) · [Q-V1.2 目标](N3L_Q_V1_2.md) · [验收矩阵](N3L_ACCEPTANCE.md) · [风险登记](N3L_RISK_REGISTER.md) · [简化 R08 清单](N3L_BENCH_REVIEW.md) · [Codex Q-V1.1 复审对照](DESIGN_06_Q11_REVIEW.md)

## 复审合同

锁定 `[AGY]` 独立分支候选 [#46](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/46) 的 `81293614e81a0a61ceb49ca79bf6ab36b00449cb`（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49204251073)）。按 [里程碑出口规则](N3L_MILESTONES.md) 与 [CR-02 / Q-V1.2](N3L_Q_V1_2.md) 逐项核对祖先关系、公开接口差异、A1～A8 主机与资料证据、R01～R11 风险状态及独立复跑结果，不新增功能代码，不改动 Codex 原有任务线（#1～#43 及 `Q-V1.1`）。

沿用严格的防误判红线：① 同一账本撤销不能证明对端停用；② 主机脚本通过不能等同实板或现场达标；③ 电池通信子系统模拟能耗不能替代整机（含传感器/LCD/ESP32-C6 底噪）实板续航；④ M4 无板出口结论与 M5 实板授权、R09 合入 `main` 授权必须严格分开登记。

## 结论

- **仅在 `[AGY]` 独立分支（Q-V1.2 口径）下，M4 无板开发收口通过（6/6，工程覆盖 40.0%，剩余 M5～M8 共 24～39 子阶段）。**
- **Codex 既有任务线（#1～#43，Q-V1.1 口径）原样保留，维持 M4 暂缓（5/6，工程覆盖 38.3%，剩余 25～40 子阶段）不变。**
- 本轮核验未发现 P0，**无板阶段相关 P1（R01、R02 主机部分、R03 主机部分、R04 主机部分、R05 Q-V1.2 主机部分、R06 Q-V1.2 主机部分、R07、R08 资料与测法部分）均已具备可复现证据并闭环**。

### 三项不可逾越的独立授权前提（本复审不自动放行）

1. **M5 实板授权单独签发**：按 [里程碑规则](N3L_MILESTONES.md)，M4 通过不等于 M5 获准上电。启动 M5 台架前，须由项目负责人另行下达实板授权，并按 [简化 R08 清单 B1～B2](N3L_BENCH_REVIEW.md) 现场核对具体出货板版次、引脚、50 Ω 天线、合规频段与电源轨安全后方可通电发射。
2. **R09 合入 `main` 单独拍板**：当前 `main` 仍停留在 `335cf08`（距离 `#43` 含 94 笔历史提交，距离 `#46` 另增 8 笔 `Antigravity` 提交，祖先链严格线性无分叉）。本复审**不合并任何历史 PR**；首次合入 `main` 前，须由项目负责人明确选择合入路径（保持双线并行或按 R09 整合顺序合入 `[AGY]` 候选树）并另行授权。
3. **主机结论严禁外推为实板/现场达标**：所有必须上板实测的物理项（真实 EWM22M Mode 0/3 切换与射频时序、含传感器/LCD/C6 底噪的电池整机 72 小时无补能续航、40 MHz 晶振温漂、真实 T1 NTP 授时、真实断电恢复与介质寿命）全部显式转入 M5/M7 实测门禁。

## 分层验收核对（A1～A8，Q-V1.2 口径）

| 项 | Q-V1.2 无板判定 | 锁定证据与可复核边界 | 转入 M5～M8 实测项 |
| --- | --- | --- | --- |
| A1 | **主机通过** | `design.ownership`、`exit.integration` 验证唯一回执分发、逆序/重复/注销/迟到/同刻超时与终态不重开；R01 限 `Dispatcher` 入口。 | M6～M7 真实收发复验 |
| A2 | **主机通过** | `design.gateway`、`design.authentication`、`design.paths` 验证 H1 严格来源；[#41](DESIGN_02_REVOCATION.md) `design.revocation` 7 组独立分端账本验证离线撤销生效边界（控制方可信停发后在途最迟 10 秒过期，旧权限动作与错误确认均为 0）。 | 真实密钥保管、撤销传播与掉电双端恢复（M5～M7） |
| A3 | **主机通过** | `recovery.clock`、`recovery.counters` 覆盖误差区间、倒退、预留与耗尽；[#45](DESIGN_03_TIME_SYNC.md) `design.time_sync`（ASan/UBSan 15/15）关闭无独立 RTC 远端控制节点冷启动拒控、71B `TS1` 固定 HMAC 向量、50 ppm 晶振漂移与 6 小时失同步自动停控。 | 真实 T1 NTP 源、40 MHz 晶振温漂、`sync_seq` 持久化（M5/M7） |
| A4 | **主机通过** | `recovery.interruptions`（连续复跑 2/2）、`recovery.storage`、`recovery.authenticated` 与 `design.time_sync` 掉电重开用例验证 5 处中断、满盘、损坏、回滚与重启后 `R1` 高水位持续防重做。 | 真实断电与独立防回滚锚点（M5/M7） |
| A5 | **主机通过（Q-V1.2）** | Q-V1.2 周期采样采用 N3-W 单帧认证上报（`sample::Endpoint`，0 逐批 ACK、0 `S1` 写盘），`qv12.baseline` 验证 8/8 重复旧样拒收且最新状态 0 回滚；原 `samples.*`（含 [#42](DESIGN_04_RECEIPTS.md) `samples.receipts` 与 `samples.continuity`）全部回归通过并保留为可选高可靠对照。 | 实际串口适配成帧、版本迁移与安全回退（M6～M7） |
| A6 | **主机通过** | `mixed.edges`、`qv12.baseline` 与 `exit.audit` 验证每节点活动路径 ≤ 1、逐编号终态守恒、无重复交付、期末无积压。 | 真实双网关并存与空口碰撞（M6～M7） |
| A7 | **主机预算通过（Q-V1.2）** | [#46](DESIGN_05_QV12.md) `qv12.baseline`（ASan/UBSan 9/9，见 [CSV](DESIGN_06_QV12_RESULTS.csv)）验证：① 故障接替市电 ≤ 28.15 s（≤ 30 s）、电池 ≤ 119.00 s（切路新样 ≤ 103.15 s，≤ 120 s，显式保留原 >60 s 负对照）；② 2h 并发控制 P95 ≤ 2.90 s / P99 ≤ 5.75 s；③ 72h 在线采样 98.97%、控制确认 98.61%/未知 0.69%/过期 0.69%/重复 0、通道占用 18.46%/35.26%、持久提交降至 1,302 次（-99.16%）、电池通信能耗 0.513/0.782 Wh/日。 | 实板整机 72h 电池续航（B6）、任务栈/堆余量、真实射频时序与 72h 实机长稳（M5/M7） |
| A8 | **资料与测法通过（Q-V1.2）** | [厂商手册快照](N3L_BENCH_REVIEW.md)（ESP32-C6 v1.6 与 EWM22M-400T22S v1.1，SHA-256 已锁定）完整；按负责人确认落地万用表 + 串口日志可执行的 **B1～B6 六项工程清单**，保留全部上电/天线/电压/热安全立即停止红线。 | 获 M5 独立授权后按 B1～B6 现场执行实物核对与台架实测（M5） |

A9（M6～M7）、A10（M8）在本出口不适用。

## 风险清单收口状态（R01～R11，Q-V1.2 口径）

| 编号 / 等级 | M4 无板部分状态（`[AGY]` Q-V1.2） | 后续承接阶段与门禁 |
| --- | --- | --- |
| R01 P1 | 主机关闭（`Dispatcher` 唯一分发） | M6～M7 实机复验 |
| R02 P1 | 主机关闭（`H1` + `#41` 分端撤销 + `#45` 网关无法伪造 `TS1`） | M5～M7 凭据保管与真实撤销传播 |
| R03 P1 | 主机关闭（`A3` + `#45` 无 RTC 节点 `TS1` 授时与 6h 失同步停控） | M5/M7 真实 NTP 源与晶振温漂 |
| R04 P1 | 主机关闭（`A4` 5 处中断与存储异常 + 重启 `R1` 防重做） | M5/M7 真实掉电 |
| R05 P1 | 主机关闭（Q-V1.2 单帧轻量采样 + 0 回滚；原 `S1/A1` 回归保留） | M6～M7 实际适配与迁移 |
| R06 P1 | 主机关闭（`#46` Q-V1.2 通道/写盘/接替/2h 压测/72h 长稳全过；原 Q-V1.1 反例保留） | M5/M7 实板续航 B6 与实机长稳 |
| R07 P1 | 已关闭（CR-02 / Q-V1.2 获项目负责人签认） | 需求变更时按总体计划第四节重开 |
| R08 P1 | 资料与测法关闭（手册 SHA-256 + 简化 B1～B6 万用表/串口清单与安全红线） | M5 获独立实板授权前先核 B1～B2 |
| R09 P1 | **保持开放（首次合入 `main` 前阻塞）** | 维护者/负责人拍板单线合入或双线策略后再执行合并 |
| R10 P2 | 跟踪中（CI `actions/checkout` Node.js 20 弃用提示） | 下次 CI 维护验证新版固定 SHA |
| R11 P2 | 跟踪中（工期与外部等待按实际里程碑滚动记录） | 每个里程碑复核 |

## 72 小时与 2 小时合成记录核账

完整数值见 [DESIGN_06_QV12_RESULTS.csv](DESIGN_06_QV12_RESULTS.csv) 与 [DESIGN_05_QV12.md](DESIGN_05_QV12.md)：

- **较 Q-V1.1（#43 模式 24/25）核心收益**：取消周期采样逐批 18B `A1` 与 `S1` 写盘、取消 48 秒高频轮询、控制/混合节点改市电 Mode 0 常听（零 WOR）后，72 小时通道总占用从 `27.71% / 48.85%` 降至 **`18.46% / 35.26%`**，持久 Flash 提交从 **`155,614` 次降至 `1,302` 次（降幅 99.16%）**，电池纯监测节点通信能耗从 `0.749～0.962 / 1.154～1.426 Wh/日` 降至 **`0.513 / 0.782 Wh/日`**。
- **反例与基线完整性**：原 `mixed.cpp` 模式 `0..25`、Codex `#43` `receipts.window`（含 61.325 秒迟发与 1.346 Wh/日超线反例）与 `qv12.baseline` 内置的 >60 秒旧口径负对照均保持运行通过，未篡改历史记录。

## 版本、差异与独立复跑证据（Antigravity 工程自检）

- **代码差异核对**：
  - `#38 (6d055f2) → #43 (04307e6)`（Codex）：`include/` 与 `src/` 变动 5 文件（+119 / -21，完成 R02 双端撤销与 R05 认证回执）。
  - `#43 (04307e6) → #46 (8129361)`（Antigravity）：`include/` 与 `src/` 仅纯新增 [time_sync.hpp](../include/greenhouse_lora/time_sync.hpp) 与 [time_sync.cpp](../src/time_sync.cpp)（+216 / -0，对既有库代码零修改）；`tests/` 仅纯新增 `time_sync.cpp`、`qv12_replay.cpp`、`qv12_baseline.py`（+1,133 / -0，对既有测试零修改）。
  - 线格式与兼容边界：GL v1 与 NS2（128 B）维持兼容；实验 D2 最大 150 B、H1 加 16 B（标准 84 B、最大 166 B）；新增实验 `TS1` 固定前缀+名称+16 B 标签，短名 `n00` + `A` 共 71 B，全部远低于 240 B 分包档。
- **锁定提交 `8129361` 独立空目录复跑环境**：Linux x86-64，G++ 13.3.0，CMake 3.28.3，Python 3.12.16，OpenSSL 3.0.13。
- **复跑结果**：重点与专项 CTest **25/25 通过**、`recovery.interruptions` 连续复跑 **2/2 通过**、Python 独立模型单测 **177/177 通过**；候选 `#46` 在 GitHub Actions 上全量 CTest **55/55** 与 Python **177/177** 双检查通过（[run 49204251073](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49204251073)）。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD=17
cmake --build build --parallel 2
ctest --test-dir build -R '^(exit[.]integration|exit[.]audit|design[.]|samples[.]|recovery[.]|mixed[.]edges|qv12[.]baseline|receipts[.]window)' -V --no-tests=error
ctest --test-dir build -R '^recovery[.]interruptions$' --repeat until-fail:2 --no-tests=error
python3 -m unittest discover -s tests -v
```

- **回退策略**：本复审分支仅含文档与 CSV 摘要；撤回只需关闭本 PR 并回到 `#46` 或 Codex `#43`（`Q-V1.1`）基线，不影响任何既有代码或状态文件。未授予合并、M5 上板、发射或发布权限。
