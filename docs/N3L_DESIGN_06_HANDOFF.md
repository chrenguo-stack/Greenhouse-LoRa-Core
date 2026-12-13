# N3-L · DESIGN-06 暂缓与复审交接

2026-12-13 · [总体计划 V1.0](N3L_MASTER_PLAN.md) · [状态](N3L_CURRENT_STATE.md) · [里程碑](N3L_MILESTONES.md) · [验收](N3L_ACCEPTANCE.md) · [风险](N3L_RISK_REGISTER.md) · [变更](N3L_CHANGELOG.md)

当前候选为 design-05/probe-yield。核对公开仓库、AGENTS.md、工作树、祖先、最新提交双检查及状态页。项目负责人确认三类负载，优先实证。下一项建议在 DESIGN-06 独立分支和 PR 归并 R02、R05、R06、R08 现状，区分仍需无板处置的缺口和实板测量项，复核 [A8](N3L_BENCH_REVIEW.md) 与[最小实测顺序](DESIGN_05_PROBE_YIELD.md)。不继续扫描理论组合。保留 Q-V1.1、全唤醒超线与 64.45 秒反例。出口仍暂缓，实板、固件、合并、发布和部署均未授权。

## 分次探测前入口

当时候选为 design-05/control-node-load。核对公开仓库、AGENTS.md、工作树、祖先、最新提交双检查、[Q-V1.1](N3L_Q_V1_1.md)、[角色对照](DESIGN_05_ROLES.md)和状态页。控制节点可不接传感器或接 1～2 个，传感器数量不直接等于上报项数。2 台、4 台控制节点仅为对照，保留 2＋8 原压力输入。下一项建议在 DESIGN-05 独立分支和 PR 验证每次探测结束检查控制队列，覆盖连续负载、部分失联与命令集中。保留功耗和接替反例，未授权合并、M5、固件或部署。

## 角色对照前入口

当时候选为 design-05/evidence-reuse。核对公开仓库、AGENTS.md、工作树、祖先、最新提交双检查、[Q-V1.1](N3L_Q_V1_1.md)、[复用边界](DESIGN_05_REUSE.md)及状态页。下一项建议在 DESIGN-05 独立分支与 PR 验证每次探测结束即检查控制队列，纳入三天连续负载和部分失联。保持 2＋8、34,560 批、8,640 条控制，不把控制方回执当节点证据。保留全唤醒超线、命令过期和接替反例。未授权合并、M5、固件或部署。

## 业务复用复核前入口

当时候选为 design-05/eight-node-review。核对公开仓库、工作树、AGENTS.md、祖先、最新提交双检查、[规模对照](DESIGN_05_SCALE.md)及[CR-01 决定](N3L_CHANGELOG.md)。项目负责人已确认 [Q-V1.1](N3L_Q_V1_1.md)，两网关、八节点，三天 34,560 批和 8,640 条控制。十节点仅作压力对照。6,912 条命令组只用于功耗对照。后续在 DESIGN-05 独立分支和 PR 核算可复用的双向证据及必要补探，保留 64.45 秒反例。未授权合并、M5、固件或部署。

## 规模复核前入口

当时候选为 fix/design-05-handover-cost。先核对公开仓库、AGENTS.md、工作树、祖先、最新提交两项检查、[接替复核](DESIGN_05_HANDOVER.md)与状态页。下一项建议在 DESIGN-05 独立分支与 PR 查明既有双向证据的可用性，逐节点验证连续负载下的补探、到期和无证据停发。保留控制优先和 Q3、Q4 反例。R02、R05、R06、R08 未关闭。不得降标、清账、合并或进入 M5。

## 接替排队整改前入口

当时候选为 fix/design-05-wake-detection，先核对最新提交两项检查、AGENTS.md、公开仓库、工作树、祖先、[唤醒复核](DESIGN_05_WAKE.md)和状态页。下一项建议在 DESIGN-05 独立分支和 PR 复核接替时的队列竞争与双向观测开销，保留首成功 60.775 秒和按需发现 61.75 秒反例。R02、R05、R06、R08 保持开放。不得降标、清账、合并或进入 M5。

## 唤醒整改前入口

当时以 fix/design-05-storage-budget 的最新双检查成功提交为候选。先核对 AGENTS.md、公开仓库、工作树、祖先、[存储复核](DESIGN_05_STORAGE.md)与状态页。建议在 DESIGN-05 另开分支与 PR，保留 19200 超时反例与 38400 候选，补查全唤醒、定向唤醒与故障发现等待。原 R02 双端撤销、R05 适配迁移、R06 设备余量与 R08 资料仍需按各自出口处理。不得降低门槛、清账、合并或进入 M5。

## 存储整改前入口

当时以 fix/design-04-sample-continuity 最新双检查成功提交为候选。先核对公开仓库、工作树、祖先、[采样整改](DESIGN_04_CONTINUITY.md)及状态页。R05 主机部分通过，真实适配和迁移未测。下一项建议在 DESIGN-05 独立分支与 PR 复核 R06，把采样入队、接收、确认及原控制账本写入等待分别计入 Q-V1.0。保持原 9600 反例与 19200 候选。R02 双端撤销和 R08 资料仍待复审。不得清空 S1 或 R1，未进入 M5。

## 上轮入口

当时见 [DESIGN-06 复审](DESIGN_06_REVIEW.md)。候选为 review/design-06-gateway-followup 的最新双检查成功提交。先核对公开仓库、工作树、祖先和检查结果，再独立分支与 PR 返回 DESIGN-04 处理 R05。保留 Q-V1.0 和反例，其他风险按复审表处理。未准入 M5。

## 初评与首轮整改记录

[DESIGN-02 整改](DESIGN_02_GATEWAY.md)已补控制来源证明和撤销后重开。[DESIGN-05 整改](DESIGN_05_FORWARDING.md)已按 84 字节核对性能，下一项依原出口重新评定 DESIGN-06。其余缺项依旧保留。

初评以 [#27](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/27) 最新双检查成功提交为复核候选。先读 [出口报告](DESIGN_06.md)、[委托确认目标](N3L_Q_V1.md)和 [A8 资料](N3L_BENCH_REVIEW.md)。下次先核对分支、祖先、工作树与 CI，保留历史交付。按原工作包独立开修复分支及 PR，先处理 DESIGN-02 的来源证明与撤销后重开反例，再核对时间、包长、恢复预算及安全资料。复跑 A1～A8 主机与资料部分，重新评定 DESIGN-06。禁止新增阶段绕过阻塞或自行开始 M5。

## 历史入口 · DESIGN-05 交付时

当时止于 [DESIGN-05 主机回放](DESIGN_05.md)及[结果表](DESIGN_05_results.csv)。[PR #26](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/26) 使用 feature/design-05-mixed-load，承接 #25 的 50d97f6。因 CI 目标为 main，审阅看[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/50d97f6468ca8ddc9fa97b4c5c95852b0b042a14...feature/design-05-mixed-load)。

1. 新一轮先核对 AGENTS.md、计划、公开仓库、工作区、main、#25～26、祖先及最新 head 的 cpp/model。保留已有工作，从含完整证据的验证基线另建独立分支和 PR。
2. 下一项 DESIGN-06 尚未开始。获准后按里程碑逐项复核 A1～A8 主机和资料部分，交叉核对 [01 约束](DESIGN_01.md)、[02 身份](DESIGN_02.md)、[03 恢复](DESIGN_03.md)、[04 兼容](DESIGN_04.md)和 [05 预算](DESIGN_05.md)。复核接口版本、风险处置、测量方法、台架资料、停止条件及恢复路径。
3. Q1～Q5 仍待产品与工程签认，主机算例不能代签。核对允许公开的目标版本、责任角色、确认依据和偏差处置。主机预算不替代设备电流、存储寿命、长稳与现场验收。R02、R05～R08 等按实际影响出口判定。未满足退出条件必须归档暂缓、阻塞项、负责人、原工作包与复审输入，不给 DESIGN-06 通过分。
4. 保持公私隔离，只用公开合成资料，禁止引入产品配置、凭据或实机记录。计划变更按模板评估确认。即使评审通过也不自动启动 M5，不合并或关闭历史 PR，不进入实板、固件、发射、部署或发布。
