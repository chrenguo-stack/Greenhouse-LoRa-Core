# N3-L 当前状态与开发基线审计

2026-12-14 · [总体计划 V1.0](N3L_MASTER_PLAN.md) · [里程碑](N3L_MILESTONES.md) · [验收](N3L_ACCEPTANCE.md) · [风险](N3L_RISK_REGISTER.md) · [变更](N3L_CHANGELOG.md)

**双线现状**：Codex 线（[Q-V1.1](N3L_Q_V1_1.md)）维持 M4 **暂缓 5/6**（[复审证据](DESIGN_06_Q11_REVIEW.md)）；`[AGY]` 独立分支（[Q-V1.2](N3L_Q_V1_2.md)）已完成 [M4 无板收口通过 6/6](DESIGN_06_QV12_REVIEW.md) 并完成三板 433.125 MHz 实板台架（**M5 5/6 通过，工程覆盖 52.5%**，仅余暂缓的 48～72 h 电池续航长测，详见 [M5 台架记录](M5_BENCH_PLAN.md)）。按负责人决定，两条线均**继续保持分支不合入 main**（R09 保持开放），未授予现场或发布权限。见[复审交接](N3L_DESIGN_06_HANDOFF.md)。

## 2026-12-17 · M5 三板 433.125 MHz 实板台架与 CRYPT 跨批次修复（Antigravity）

- main 335cf08。`docs/m5-two-board-bench-progress` 承接 `[AGY]` [#48](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/48) 的 `2696fa6`（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49211948150)），[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/2696fa6...docs/m5-two-board-bench-progress)回填三板实板台架脱敏结论，并将实板发现的 `CRYPT_H/L`（`0x07..0x08`）清零修复回填进公开仓 [ewm22m.cpp](../src/ewm22m.cpp) 与回归单测；Codex 既有任务线（#1～#43 及 `Q-V1.1`）原样保留。
- [M5 三板实板记录](M5_BENCH_PLAN.md#2026-12-17--三板-433125-mhz-实板台架进展antigravity-工程自检--脱敏摘要)完成私有仓独立台架固件三板实测（ESP32-C6 + EWM22M-400T22S，433.125 MHz / 10 dBm / 2.4 kbps / 240 B / `C2` 临时配置 / HMAC-SHA256）：① **M5-01 通过**：B1 50 Ω 天线/频段/禁发互锁确认，B2 万用表实测 3.3 V 轨 **`3.29 V`**、射频模组 5 V 轨 **`4.68 V`**（110 分钟零重启）；② **M5-02 / M5-03 通过**：Mode 2 读 PID 与出厂寄存器、`C2` 临时写 `00..06` 并清零 `07..08`（解决预配旧板与全新白板静默不互通）、无天线互锁与 Mode 3 连续休眠 ≥ 490 s 全部通过；③ **M5-04 通过**：两板稳态采样 `16/16 = 100.00%`、110 分钟 20× 高压对发 `649/663 = 97.89%`、315 条控制 **`P50 = 816 ms`、`P95 = 832 ms`、`P99 = 2,784 ms`**；三板拔主切备中，备网关事前严格静默，拔主后市电控制 **`19.80 s`（≤ 30 s）** 完成首条备网关 `EXEC_OK` 且跨网关防重放拦截旧号 0 重复，电池监测 Mode 3 节点 **`≤ 63.3 s`（≤ 120 s）** 切备并维持 `4/4 = 100%` 送达（每 60 s 活跃仅 ~750 ms）；④ **M5-06 通过**：冷启动拒控、`TS1` 自动授时、物理断电恢复及跨刷写 NVS 高水位（`cmd_hw = 3330`）均通过；⑤ **M5-05** Mode 3 切发冒烟通过，完整 48～72 h 电池深睡长测按负责人决定暂缓（暂不计分）。Antigravity 工程自检。
- 按“部分实现不提前给分”规则，M5-01、M5-02、M5-03、M5-04、M5-06 计入完成：`[AGY]` 分支当前 **M4 6/6、M5 5/6、工程覆盖 52.5%**（剩余 19～34 子阶段），继续保持不合入 `main`。

## 2026-12-14 · M5 授权启动与通用 EWM22M 驱动（Antigravity）

- main 335cf08。`feature/m5-01-ewm22m-driver` 承接 `[AGY]` [#47](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/47) 的 `9e0349a`（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49209293728)），[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/9e0349a...feature/m5-01-ewm22m-driver)记录 M5 实板台架授权、执行映射及通用可移植 C++17 `Ewm22mDriver` 与主机故障注入测试；Codex 既有任务线（#1～#43 及 `Q-V1.1`）原样保留。
- [M5 台架计划与 EWM22M 驱动](M5_BENCH_PLAN.md)主机前置完成（合同 `64dec0c`，实现 `811719c`）：新增零 OS/OpenSSL 依赖的 [ewm22m.hpp](../include/greenhouse_lora/ewm22m.hpp) / [ewm22m.cpp](../src/ewm22m.cpp)，覆盖 Mode 0/2/3 状态机（首版禁止 WOR Mode 1）、AUX 有界防卡死等待（含 ≥ 2 ms 稳定余量）、Mode 2（9600 8N1）`C0/C1/C2` 寄存器读写与回显校验、Mode 0 定点 3 字节头封装及 240 B 上限保护。Debug 与 ASan/UBSan 均 **5/5 通过**。Antigravity 工程自检。
- 主机驱动前置不提前计入 M5 实板分值：`[AGY]` 分支当前 M4 6/6、**M5 0/6（已授权启动）**、工程覆盖维持 **40.0%**，剩余 M5～M8 共 24～39 子阶段。下一步待项目负责人确认桌面实物 B1～B2 安全核对（板数、50 Ω 天线、合规频段与 5V/3.3V 万用表轨压）后，产出最小 ESP32-C6 台架固件推进 B3～B6 实板实测。继续保持不合入 `main`。

## 2026-12-14 · DESIGN-06 Q-V1.2 无板收口复审（Antigravity）

- main 335cf08。`review/design-06-qv12-exit` 承接 `[AGY]` [#46](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/46) 的 `8129361`（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49204251073)），[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/8129361...review/design-06-qv12-exit)仅含正式复审报告、合成 CSV 与控制面状态更新；Codex 既有任务线（#1～#43 及 `Q-V1.1`）原样保留。
- [DESIGN-06 Q-V1.2 复审](DESIGN_06_QV12_REVIEW.md)与[合成结果表](DESIGN_06_QV12_RESULTS.csv)对锁定提交 `8129361` 完成空目录独立复跑（重点 CTest 25/25、`recovery.interruptions` 连续 2/2、Python 177/177；候选 `#46` CI 全量 CTest 55/55 与 Python 177/177 通过），核清 A1～A8 主机与资料证据、R01～R11 风险归属与 `#43 → #46` 纯增量差异。结论：**`[AGY]` 独立分支（Q-V1.2 口径）M4 无板收口通过（6/6，工程覆盖 40.0%，剩余 M5～M8 共 24～39 子阶段）**；Codex `Q-V1.1` 线维持 M4 暂缓 5/6、覆盖 38.3%、剩余 25～40 子阶段不变。Antigravity 工程自检。
- **独立授权前提不变**：M4 通过不自动放行 M5 上板或合并 `main`。下一步由项目负责人拍板两件事：① 是否单独签发 M5 实板台架授权（先按 [简化 R08 清单 B1～B2](N3L_BENCH_REVIEW.md) 核对实物、50 Ω 天线与合规频段）；② 是否以及如何处置 R09 合入 `main` 策略。8～19 周情景估算沿用，未授予合并、实板或发布权限。

## 2026-12-14 · DESIGN-05 Q-V1.2 主机基线对照（Antigravity）

- main 335cf08。`feature/design-05-qv12-baseline` 承接 `[AGY]` [#45](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/45) 的 `614c2bd`（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49203312060)），仅面向 `Q-V1.2` 独立分支推进，Codex 既有任务线（#1～#43）、`mixed.cpp` 模式 `0..25` 与 `Q-V1.1` 反例原样保留。PR 对 main 含累计历史，[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/614c2bd...feature/design-05-qv12-baseline)仅含 `Q-V1.2` 主机回放夹具、专项审计与证据归档。
- [DESIGN-05 Q-V1.2 主机对照](DESIGN_05_QV12.md)全部通过（合同 `866410b`，实现 `4ec609e`）：基于真实 `Router`、`Dispatcher`、`sample::Endpoint` 与 `TS1` `NodeClock`，验证 2 网关 + 8 节点（6 台电池 Mode 3 + 2 台市电 Mode 0，无 WOR）在故障接替（市电 25.275/28.150 s ≤ 30 s；电池 100.700/103.150 s 切路新样与 118.500/119.000 s 周期样均 ≤ 120 s，保留原 >60 s 负对照）、2 小时 240 条控制压测（P95 1.600/2.900 s、P99 2.425/5.750 s）与 72 小时真实长稳（在线采样 98.97%、控制确认 98.61% 且零重复、通道占用降至 18.46%/35.26%、持久写盘由 155,614 次降至 1,302 次降幅 99.16%、电池通信子系统模型能耗 0.513/0.782 Wh/日）。ASan/UBSan 9/9 与邻近回归 7/7 通过。Antigravity 工程自检。
- 原工作包补强不重复计分。M4 仍暂缓 5/6，工程覆盖维持 38.3%，剩余 25～40 子阶段、8～19 周情景估算不变。`[AGY]` 线按 `Q-V1.2` 所需的无板主机前置条件（`#44` CR-02/简化 R08、`#45` TS1 认证授时、`#46` Q-V1.2 主机基线 + 继承 R02 控制双端撤销）已齐备，下一步可进入 `DESIGN-06` 复审 M4 出口。未授权合并、M5、实板或发布。

## 2026-12-14 · DESIGN-03 无 RTC 控制节点认证授时 TS1（Antigravity）

- main 335cf08。`feature/design-03-time-sync` 承接 `[AGY]` [#44](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/44) 的 `2bb0565`（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49199814052)），仅面向 `Q-V1.2` 独立分支推进，Codex 既有任务线（#1～#43）原样保留。PR 对 main 含累计历史，[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/2bb0565...feature/design-03-time-sync)仅含 `TS1` 认证授时主机模块、专项测试与证据归档。
- [DESIGN-03 认证授时](DESIGN_03_TIME_SYNC.md)主机通过（合同 `be3c7c0`，实现 `3d5b9e9`）：补齐无独立 RTC 远端控制/混合节点冷启动拒控、71 字节 `TS1` 认证授时（独立 Python HMAC 固定向量 `edbcb6c22d640e5e1f355eab32937db2` 一致）、50 ppm 晶振漂移边界、6 小时失同步自动停控、防重放/防回拨及断电重启后 `R1` 高水位持续防重做。ASan/UBSan 15/15、全量 CTest 54/54、Python 177/177 通过。Antigravity 工程自检。
- 原工作包补强不重复计分。M4 仍暂缓 5/6，工程覆盖维持 38.3%，剩余 25～40 子阶段、8～19 周情景估算不变。下一步在 `[AGY]` 线执行 `DESIGN-05` 的 `Q-V1.2` 最小主机对照（无 ACK 轻量采样 + Mode 0 市电控制 + Mode 3 电池监测 + 极低频探测 + 拆分 2h 并发压测 / 72h 真实长稳），再交 `DESIGN-06` 复审 M4 出口。未授权合并、M5、实板或发布。

## 2026-12-14 · CR-02 / Q-V1.2 变更与 R05 独立复审（Antigravity）

- main 335cf08。docs/cr-02-q-v1-2 承接 [#43](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/43) 的 04307e6（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49182177920)），并同步 [#40](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/40) 的方案 A 协作规范至 [AGENTS.md](../AGENTS.md)。PR 对 main 含累计历史，[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/04307e6...docs/cr-02-q-v1-2)仅含文档与变更登记；Codex 既有任务线（#1～#43）原样保留。
- **Antigravity 独立复审（PR #42 / R05）**：在隔离目录对 `9c4a1de` 复跑 ASan/UBSan 专项 CTest 8/8 通过，并用独立 Python HMAC 脚本复核固定向量一致；确认移除裸 `confirm(id)` 后主机原型有条件通过，同时指出 18 字节 A1 无批号/节点号、协商能力位未升级，且下游 [#43](DESIGN_05_RECEIPT_WINDOW.md) 暴露出逐批确认与 48 秒轮询导致通道占用 48.85%、单机能耗 1.154～1.426 Wh/日。
- **CR-02 / Q-V1.2 确认与复盘修订**：按项目负责人确认发布 [Q-V1.2](N3L_Q_V1_2.md)、[简化 R08 清单](N3L_BENCH_REVIEW.md) 与 [CR-02 记录](N3L_CHANGELOG.md)：① 只简化周期采样（对齐 N3-W 轻量单帧、无逐批 ACK 与强制清账，正常在线到达率 ≥ 98%）；② 不放松控制命令底线（D2+H1+R1 与零误动不变），补充无 RTC 远端控制节点上线/路由确认时由 T1 经网关下发认证授时；③ 供电与射频彻底分家（市电控制/混合节点固定 Mode 0 常听、首版放弃 WOR；电池纯监测节点发完进 Mode 3 休眠，整机 72 小时续航交 M5 实板定音）；④ 保留极低频链路探测、监测接替放宽至 120 秒，并拆分 1～2 小时控制压测与 72 小时真实高频长稳；⑤ R08 工程台架清单收敛为「万用表 + 串口日志」可落地的 B1～B6 六项。Antigravity 工程自检。
- 纯变更与规范文档不重复计分。M4 仍暂缓 5/6，工程覆盖维持 38.3%，剩余 25～40 子阶段、8～19 周情景估算不变。下一步在 `[AGY]` 线按 Q-V1.2 补跑轻量采样 + Mode 0 市电控制 + 极低频探测主机对照，并确认控制节点上线授时合同后复审 M4 出口。未授权合并、M5、实板或发布。

## 2026-12-14 · DESIGN-05 回传与静默检查

- main 335cf08。design-05/receipt-window 承接 [#42](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/42) 的 9c4a1de（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49176762049)）。对 main 的 PR 含累计历史，[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/9c4a1de44dafc8b02ddce7a1b42e3d54e09d05a5...design-05/receipt-window)仅限主机测试和文档。首次集成另审 R09。
- [R06 四组固定输入](DESIGN_05_RECEIPT_WINDOW.md)交付确认窗口与排队候选。48 秒主动检查未冻结。迟发叠加忙区达 61.325 秒，加倍集中定向唤醒约 1.346 Wh/日，R06 仍为 P1。建议下一项整理 DESIGN-06 的 R08 资料与停止条件。R02、R05 证据待复核。
- M4 暂缓 5/6，覆盖 38.3%。不重复计分。Q-V1.1 不变，剩余 25～40 子阶段、8～19 周情景估算沿用，外部等待含 CI。未启动 M5。

## 2026-12-13 · DESIGN-04 可靠确认与清账

- main 335cf08。design-04/verified-receipts 承接 [#41](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/41) 的 e4b902a（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49174248134)）。PR 对 main 含历史，[本阶段增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/e4b902aad7aa496a6d740b905aaff3d79a539ac0...design-04/verified-receipts)独立核查，首次集成另审 R09。
- [R05 可靠确认](DESIGN_04_RECEIPTS.md)主机通过，与 R02 一起待 DESIGN-06 复审。建议下一项在 DESIGN-05 核对 18 字节回传、迟发及集中负载。R08 仍开放。
- Q-V1.1 不变，M4 5/6，覆盖 38.3%，整改不重复计分。沿用剩余 25～40 子阶段、8～19 周情景估算，外部等待含 CI。未启动 M5。

## 2026-12-13 · DESIGN-02 双端撤销

- main 335cf08。design-02/dual-revocation 承接 [#39](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/39) 的 a51ab9b（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49126788593)）。对 main 的 PR 含前序历史，[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/a51ab9b79203ed2ec3598f3ab94e4b828b96b043...design-02/dual-revocation)单独复核。首次集成前另审 R09。
- [R02 双端主机验证](DESIGN_02_REVOCATION.md)通过，待 DESIGN-06 复核。控制方可信停发后旧在途最多存活 10 秒，不能由此推定节点已收到撤销。建议下一项回 DESIGN-04 处理 R05。R06、R08 仍开放。
- 不重复计分。M4 5/6，工程覆盖 38.3%，沿用剩余 25～40 子阶段、8～19 周情景估算，外部等待含 CI。Q-V1.1 不变。未启动 M5。

## 2026-12-13 · 多执行体协作规范固定（Antigravity）

- main 335cf08。docs/multi-agent-workflow 承接 [#39](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/39) 的 a51ab9b（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49126788593)）。CI 面向 main，PR 含累计历史，[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/a51ab9b79203ed2ec3598f3ab94e4b828b96b043...docs/multi-agent-workflow)仅更新 [AGENTS.md](../AGENTS.md)、[总体计划](N3L_MASTER_PLAN.md) 与本状态页。
- 按项目负责人确认将多执行体协作方案 A 固化为仓库规范：沿用阶段分支命名，以 PR 标识（如 `[AGY]`）、Commit `Executed-by` 尾标及文档据实署名区分归属，只追加不改写其他执行体历史记录。Antigravity 工程自检。
- 纯规范维护不加分。M1 5/5、M2 14/14、M3 5/5、M4 5/6，工程覆盖 38.3%，剩余 25～40 子阶段、8～19 周情景估算不变。R02、R05、R06、R08 与后续交接入口维持 [#39 复审结论](N3L_DESIGN_06_HANDOFF.md)，未进入 M5、合并或发布。

## 2026-12-13 · DESIGN-06 无板收口复审

- main 335cf08。design-06/q11-exit-review 承接 [#38](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/38) 的 6d055f2（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49124616391)）。CI 面向 main，PR 含累计历史，[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/6d055f2fa84436d0d2b7cf4f826eef502e3c9b0f...design-06/q11-exit-review)只含复审与合成记录。首次合并前另核 R09。
- [复审](DESIGN_06_Q11_REVIEW.md)维持暂缓。R02 双端撤销、R05 可信清账、R06 迟发与功耗反例、R08 板级资料未关闭。建议先返回 DESIGN-02，验证独立账本下的撤销边界。
- M1 5/5、M2 14/14、M3 5/5、M4 5/6，工程覆盖 38.3%。复审不重复计分。沿用剩余 25～40 子阶段、8～19 周情景估算，外部等待含 CI。未变更 CR-01。

## 2026-12-13 · DESIGN-05 分次探测与实测准备

- main 335cf08。design-05/probe-yield 承接 [#37](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/37) 的 02df18a（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49123669249)）。[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/02df18a30129d607aec4521281c1da09966b9dc4...design-05/probe-yield)仅含主机测试、构建登记和文档。
- [三类节点分次调度](DESIGN_05_PROBE_YIELD.md)一次回放通过。停止扩展理论扫描，下一项建议回到 DESIGN-06 复核未关闭项与实测准备。R02、R05、R06、R08 仍开放。
- Q-V1.1 两网关八节点，原包整改不加分。M4 5/6、工程覆盖 38.3%、剩余 25～40 子阶段、8～19 周情景估算不变，外部等待含 CI。未进入 M5。

## 2026-12-13 · DESIGN-05 节点角色与采样长度

- main 335cf08。design-05/control-node-load 承接 [#36](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/36) 的 e39b2e8（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49121528791)）。[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/e39b2e8bf27f3408cd5c57f40472aa4575c5f7c3...design-05/control-node-load)仅含主机测试、构建登记及文档。
- [A7 角色对照](DESIGN_05_ROLES.md)按实际项数计费，控制节点不接传感器或接 1～2 个。短包减轻上报压力，命令集中可使单台超线。R02、R05、R06、R08 仍开放。下一项建议在 DESIGN-05 分次调度连续试验中保留角色差异。
- Q-V1.1 两网关八节点，原包整改不加分。M4 5/6、工程覆盖 38.3%、剩余 25～40 子阶段、8～19 周情景估算不变，外部等待含 CI。未进入 M5。

## 2026-12-13 · DESIGN-05 业务与探测复用

- main 335cf08。design-05/evidence-reuse 承接 [#35](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/35) 的 112a3a1（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49119614628)）。[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/112a3a1424398b92d27cfaa3e0059ac85a0f3dc1...design-05/evidence-reuse)仅含公开主机测试、构建登记和文档。
- [A7 业务回执与补探](DESIGN_05_REUSE.md)确认控制方成功记录不能替节点续期。恢复后预留空档可缓解探测过期，连续占用会阻塞临时命令。下一项建议在 DESIGN-05 连续回放中验证逐次让行与全唤醒功耗。R02、R05、R06、R08 仍开放。
- Q-V1.1 两网关八节点，原包整改不加分。M4 5/6、工程覆盖 38.3%、剩余 25～40 子阶段、8～19 周情景估算不变，外部等待含 CI。未进入 M5。

## 2026-12-13 · DESIGN-05 首版规模复核

- main 335cf08。design-05/eight-node-review 承接 [#34](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/34) 的 7f3d7f4（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49117460327)）。[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/7f3d7f4d54fd6075085066cd783d8c2331a04b02...design-05/eight-node-review)仅含主机测试、构建登记与文档。
- [八节点与十节点](DESIGN_05_SCALE.md)分别核对固定全网压力和固定单机业务量。按需三次往返的接替片段由 67.95 秒缩短至 55.15 秒，单节点仍有 64.45 秒反例。[CR-01](N3L_CHANGELOG.md) 已确认两网关八节点，72 小时 34,560 批和 8,640 条控制。十节点保留压力对照。R02、R05、R06、R08 仍开放。
- 原包复核不加分。M4 5/6、工程覆盖 38.3%、剩余 25～40 子阶段、8～19 周情景估算不变，外部等待含 CI。未进入 M5。

## 2026-12-13 · DESIGN-05 接替排队与探测成本

- main 335cf08。fix/design-05-handover-cost 承接 [#33](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/33) 的 ca67733（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49116287386)）。[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/ca67733adc0ecfdaec13e799bd1b0b14e7ce2578...fix/design-05-handover-cost)仅含公开主机测试、构建登记和文档。
- [A7 排队与探测](DESIGN_05_HANDOVER.md)保留控制优先。三次往返比四次在十节点加倍组少占 14 秒。首批让行时控制尾延迟超线，每分钟预查时能量超线。下一项建议在 DESIGN-05 复核双向证据来源和必要补探。R02、R05、R06、R08 仍开放。
- 原包整改不加分。M4 5/6、工程覆盖 38.3%、剩余 25～40 子阶段、8～19 周情景估算不变，外部等待含 CI。未进入 M5。

## 2026-12-13 · DESIGN-05 唤醒与故障发现

- main 335cf08。fix/design-05-wake-detection 承接 [#32](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/32) 的 e18f59d（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49090502922)）。[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/e18f59dcea529eeb0257819ac2ed07521f0d675a...fix/design-05-wake-detection)仅含公开主机测试、构建登记和文档。
- [A7 唤醒与接替](DESIGN_05_WAKE.md)优先验证 500 ms 周期。固定负载下加倍组控制 p95 为 4.05 秒。换故障时刻后备用首成功最慢 60.775 秒。下一项建议在 DESIGN-05 处理接替时的排队冲突和有效观测成本。R02、R05、R06、R08 仍开放。
- 原包整改不加分。M4 5/6、工程覆盖 38.3%、剩余 25～40 子阶段、8～19 周情景估算不变，外部等待含 CI。未进入 M5。

## 2026-12-13 · DESIGN-05 存储整改

- main 335cf08。fix/design-05-storage-budget 承接 [#31](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/31) 的 62725f6（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49089545157)）。[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/62725f6972b74b393ee8f465fa38ea24d8651244...fix/design-05-storage-budget)仅改测试、构建登记及文档。
- [A7 存储预算](DESIGN_05_STORAGE.md)核算 155,614 次业务提交。19200 加倍传输、50 ms 提交时控制 p95 超时，38400 候选同组通过。接收端写入、全唤醒余量和实际时序仍需复核。R02、R05、R06、R08 仍有开放部分。下一项建议在 DESIGN-05 复核唤醒与故障发现等待。
- 原工作包整改不加分。M4 5/6、工程覆盖 38.3%、剩余 25～40 子阶段、8～19 周情景估算保持不变，外部等待含 CI。未授权 M5。

## 2026-12-13 · DESIGN-04 整改

- main 335cf08。fix/design-04-sample-continuity 承接 [#30](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/30) 的 1b92e2e（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49088193068)）。[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/1b92e2e3408bdb5c8a4843158edbced1f79e8f93...fix/design-04-sample-continuity)仅改主机库、测试和文档。未合入 main。
- [A5 主机复核](DESIGN_04_CONTINUITY.md)完成批号、补发、接收去重及四档容量检查。控制账本和采样目录隔离。R05 保留适配和迁移，建议下一项回 DESIGN-05 核对 R06 存储代价。R02、R08 仍开放。原工作包整改不加分，M4 5/6、总体 38.3%，剩余 25～40 个子阶段，8～19 周情景估算不变，CI 等待另计。

## 2026-12-13 · DESIGN-06 复审

review/design-06-gateway-followup 承接 [#29](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/29) 的 7759d53，[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49087915114)。[A1～A8 复审](DESIGN_06_REVIEW.md)验证在途撤销未误确认。R02、R05、R06 及 R08 仍有未关闭部分，下一项为 DESIGN-04 的 R05。两项原包整改和本次复审均不新增分值，M4 5/6，工程覆盖 38.3%，剩余 25～40 个子阶段，8～19 周情景估算不变。外部等待为 CI，设备与现场排期另计。

## 2026-12-13 · DESIGN-05 整改

fix/design-05-forwarding-budget 承接 [#28](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/28) 的 02bb4f5（[双检查成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49087588641)）。[84 字节复测](DESIGN_05_FORWARDING.md)保留 9600 加倍超时，19200 两组候选满足合成门槛。下一项复审 DESIGN-06。M4 5/6、总体 38.3%、25～40 个子阶段及 8～19 周情景估算不变。

## 2026-12-13 · DESIGN-02 整改

fix/design-02-gateway-proof 承接 #27 的 04c9d62。[R02 主机证据](DESIGN_02_GATEWAY.md)。来源证明通过，旧授权失效。新增 16 字节的开销转 DESIGN-05 复核。R03～R06 与 R08 仍按原出口处理，M4 5/6、总体 38.3%、25～40 个子阶段及 8～19 周情景估算不变。

## 2026-12-13 · DESIGN-06 增量

- main 335cf08，#26 的 653ad9a 为候选基线。[PR #27](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/27) 在 review/design-06-host-exit 上独立提交，[本阶段增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/653ad9a22580d7281a65f2f8225f3ef93f440c42...review/design-06-host-exit)未改核心与工作流。b6044d5 [cpp 和 model 成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49085364222)，归档提交见[最新检查](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/27/checks)。
- 按项目负责人委托代定首版目标，完成 M1 第五项的目标确认。主机复测见 A1～A7。R02、R05、R06 与 R08 的设计或资料缺口阻塞退出。按原工作包修复后复审。下列旧记录按当时状态保留。

## 2026-12-13 · DESIGN-05 增量

- main 为 335cf08，#24、#25 开放。独立分支 feature/design-05-mixed-load 和 [PR #26](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/26) 承接 #25 的 50d97f6。[实现 6cf767b](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/6cf767bd4fbb2ceb96bfec309484f5509fa88e23) 的 [cpp 与 model](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49053020257) 成功。最终文档提交另核对[最新检查](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/26/checks)。
- A6 主机通过，A7 本阶段预算已交付，产品达标仍受阻。9 个边界场景和 9 组矩阵通过。已修复探针中短断连后提前补发的问题。长时试验 11 步时隙组控制 39 条未知、38 条未发过期，详见[逐类结果](DESIGN_05_results.csv)。不得将合成数字用作签认门槛。

## 2026-12-13 · DESIGN-04 增量

- main 为 335cf08，#23、#24 开放。独立分支 feature/design-04-sample-compat 和 [PR #25](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/25) 承接 #24 的 820ec33。[实现 e876558](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/e87655848b313c509c7513f012f8adb9971e4b48) 的 [cpp 与 model](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49051598616) 成功。文档提交另核对[最新检查](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/25/checks)。
- A5 通过主机功能验收。18 条向量和 378 组长度组合已核对。R05 保留实际链路预算、真实字典、批号连续性与设备迁移复验。R06 混合负载为下一工作包，Q1～Q5 待签认。

## 2026-12-13 · DESIGN-03 增量

- main 仍为 335cf08，#20～23 均开放。新增 feature/design-03-time-recovery 和 [PR #24](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/24)，继承 #23 的 3d0d2d2。[实现 bc7a5a8](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/bc7a5a8405c06de49ae8fde624414a3372a2769a) 的 [cpp 与 model](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49049702371) 成功。文档提交另核对[最新检查](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/24/checks)。
- A3、A4 主机功能通过。六条进程退出轨迹均未重复执行。R03、R04 的真实校时、防回滚设施、掉电及介质验证保留。R02 与 R05～R09 仍按各自出口处理。

## 2026-12-13 · DESIGN-02 增量

- main 335cf08，#20～22 开放，#22 的 ced9e56 相对 #20 仅改 README 和六份规划文档。#21 最新交接为 1a2c58d。独立分支 feature/design-02-ack-auth 见 [PR #23](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/23)。
- [实现 0dabf88](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/0dabf88ef6d92a72dc443fdc976e5fccd5cd70a5) 的 [cpp 和 model](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/49048909669) 成功。后续文档提交另核对 [PR 最新检查](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/23/checks)。A1 新入口通过，A2 仅在模拟可信通道与预置会话条件下通过。R02 的产品信任边界及 R03～R09 仍需处理。

## 进度账

| 里程碑 | 计入项 | 贡献 | 依据与缺口 |
| --- | ---: | ---: | --- |
| M1 | 5/5 | 5.00 | [Q-V1.1 负责人确认与工程复核](N3L_CHANGELOG.md)，仅确认目标 |
| M2 | 14/14 | 10.00 | SIM-01～14 主机证据齐备 |
| M3 | 5/5 | 15.00 | CORE-01～05 主机分支验证完成 |
| M4 | 5/6 | 8.33 | 专项评审、分发与认证、时间与恢复、采样兼容、混合负载与资源预算已交付 |
| M5～M8 | 0/24 个基本工作包 | 0.00 | 公开仓库没有足以判定硬件、产品、系统或现场通过的证据 |

工程覆盖 = 5 × 5/5 + 10 + 15 + 10 × 5/6 ≈ **38.3%**。M1 第五项已按 CR-01 复核，DESIGN-06 暂缓不计分，剩余 1 + 24～39 = **25～40 个子阶段**。本轮外部等待为 GitHub CI，未发生跨日阻塞。尚无稳定吞吐依据，8～19 周情景估算不变，外部等待另计。首版规模按 CR-01 调整，权重、硬件边界与周期不变。

## 规划时审计快照（DESIGN-02 前）

- 公开仓库 chrenguo-stack/Greenhouse-LoRa-Core。main 为 [335cf08](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/335cf084c0813a841651e89323bfac3a4a8963a2)，含 SIM-01；完整主机基线为 [232110d](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/232110d7132814ad80a5d6957f3a572eb92d7bd8)。本次规划前 PR #1～#21 均开放。下表是审计时刻的 head，后续更新以 GitHub 为准。
- 逐个执行 git merge-base --is-ancestor 验证 #1～#20 的 head 均可从 232110d 追溯。#1、#2、#3 曾在 8dd5494 汇合。相对 main，完整基线新增历史 31 个提交，累计涉及 111 个文件。#21 是另一条文档分支，原始 b2cda24 不在 #20 历史中。不得直接相加 PR 变更量。未执行合并或关闭。
- GitHub 检查汇总中 #1～#14 各有 model 成功，#15～#20 各有 cpp 和 model 成功。#21 面向 DESIGN-01，未触发仅针对 main 的工作流，无 CI 通过结论。后续文档 PR 也要按实际目标分支判断。
- 重新在 232110d 的干净构建目录使用 G++ 14.2、CMake 3.31.10 和 C++17 构建，CTest 21/21、Python 177/177 通过。覆盖 5,731 个帧输入、605 组事务、2,862 条选路快照、九组 48 小时合成输入和恢复轨迹。历史 [CORE-05 核账](CORE_05.md)及 [DESIGN-01 探针](DESIGN_01.md)仍适用。再次观察到 sequential_ack=0、by_id_ack=1。反例测试通过不表示风险消除。
- 实板、现场、合入与发布未获本次审计确认。主机对照不能关闭 R02～R08 的设备及产品前置条件。当前可继续 DESIGN-02 主机工作，不能据此进入 M5。

## 交付物与证据索引

[SIM-01 起始测试](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48945487770)及[架构](architecture.md)。#2 是规划和证据维护，不另算模拟阶段。

| 阶段 | PR | 审计时 head | 检查记录 |
| --- | --- | --- | --- |
| SIM-02 | [#1](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/1) | [46e07ee](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/46e07ee521e153f6fa1e945616fc2186ca4603d7) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48958549110) |
| SIM 计划 | [#2](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/2) | [1a4072e](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/1a4072e10f624760909ece51ee0f4e7add7e6f15) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48960826305) |
| SIM-03 | [#3](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/3) | [6f5d4f1](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/6f5d4f17f9e00e39e7e7bf97dcbd93f59ad83eaa) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48960743513) |
| SIM-04 | [#4](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/4) | [9e40447](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/9e4044778a20198c53422d4c5a7dd6a8da48f622) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48962290965) |
| SIM-05 | [#5](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/5) | [211c806](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/211c80672cce122222de77cbda7795dd87beb6aa) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48963099390) |
| SIM-06 | [#6](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/6) | [3fc58df](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/3fc58dfc476decd030fd91087acbdc13afb74891) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48963764068) |
| SIM-07 | [#7](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/7) | [5d455d7](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/5d455d71f76d1d3ec83726b773f4b740c8d52321) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48965739632) |
| SIM-08 | [#8](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/8) | [565738f](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/565738f3a7f592ad6edfb5213ad26255f762a4a3) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48966379478) |
| SIM-09 | [#9](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/9) | [145990c](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/145990c6dddb693d0855b41af8dc420e7be9bef1) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48967795519) |
| SIM-10 | [#10](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/10) | [9a1e61a](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/9a1e61a2d0ed5d2d630c3a5f06f5f481f98d3f56) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48970040700) |
| SIM-11 | [#11](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/11) | [8f942b1](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/8f942b1ec557bfe59581bc4330e50b3cfe7b5971) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48985768120) |
| SIM-12 | [#12](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/12) | [fb46576](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/fb4657694af2807af2ea950de51c5fcfbc76b5ab) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48986224541) |
| SIM-13 | [#13](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/13) | [0e518cf](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/0e518cf7ff7c2c7dd7af82719891ac5fac774e5c) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48986748042) |
| SIM-14 | [#14](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/14) | [f935972](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/f9359724d82418aba3f0b1dcbc309cfb9b9d20aa) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48987511733) |
| CORE-01 | [#15](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/15) | [777378f](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/777378f35b3b64489d915d5bfd89574695614324) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48989316282) |
| CORE-02 | [#16](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/16) | [d191ff7](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/d191ff7d9d916725dc4eb6f03e9ed1a89aa9f381) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48989889981) |
| CORE-03 | [#17](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/17) | [992ced9](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/992ced9da794554c6b86fc415b3dc45219348279) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48991169805) |
| CORE-04 | [#18](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/18) | [d9824e2](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/d9824e21076a100d778d065e0c25e6a39eba10b4) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48992749466) |
| CORE-05 | [#19](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/19) | [e56bf7e](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/e56bf7ebe43f2d9903673de3bcdb8f454ad4b4c7) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48994171325) |
| DESIGN-01 | [#20](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/20) | [232110d](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/232110d7132814ad80a5d6957f3a572eb92d7bd8) | [成功](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48995237005) |
| DESIGN-02 原交接 | [#21](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/21) | [b2cda24](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/b2cda249f08f4ef0db1c9a22d3cb2d6bc6fbd9a7) | 未触发 |

## 下次更新

1. 重查仓库可见性、main、依赖 head、工作区和同名开发分支。核对比较起点、实际文件变化和绑定当前 SHA 的 CI。
2. 维护本页顶部状态、计分和阻塞。历史表保留为快照，追加本阶段分支、提交、PR、运行记录和未验证范围。
3. 每次交付报告里程碑、退出项变化、总进度、剩余子阶段与周期、风险及下一项。重估时记录实际投入、外部等待、范围差异和确认依据。
