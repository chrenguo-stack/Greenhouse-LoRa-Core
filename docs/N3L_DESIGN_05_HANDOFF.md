# N3-L · DESIGN-04 交付与 DESIGN-05 入口

2026-12-13 · [总体计划 V1.0](N3L_MASTER_PLAN.md) · [状态](N3L_CURRENT_STATE.md) · [里程碑](N3L_MILESTONES.md) · [验收](N3L_ACCEPTANCE.md) · [风险](N3L_RISK_REGISTER.md) · [变更](N3L_CHANGELOG.md)

本轮止于 [DESIGN-04](DESIGN_04.md) A5 主机验证。[PR #25](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/25) 使用 feature/design-04-sample-compat，从 #24 的 820ec33 继续。目标 main 含累计差异，请按[阶段增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/820ec33068d89721de7b2f5f1c62f3c62a168cf9...feature/design-04-sample-compat)复核。

1. 下一轮先读 AGENTS.md 与上列计划，重查公开仓库、工作区、main、#24～25、祖先、候选 head 和 cpp/model。依赖未变时从最新完整验证基线另建分支及 PR，保留用户工作。
2. 延续 [D2 认证和分发](DESIGN_02.md)、[可信时间与恢复](DESIGN_03.md)、[采样端点](../include/greenhouse_lora/samples.hpp)。NS 报文长度为 79 + 节点和网关名称总字节数 + 9 × 项数。能力交换另计，D2 可达 150 字节。不能将候选封装、字典或预算视作设备规格。
3. 下一项 DESIGN-05 尚未执行。获准后围绕 A6、A7 先写合同和失败测试，复用 DESIGN-01 混合负载反例及 CORE-05 长时输入。控制与上报共用有限资源，计入在服、重试、过期、切换、失联与错峰补发。按原编号核账，报告峰值、尾延迟、拒绝、未知和未恢复。区分主机堆栈与缓冲预算和设备实测。Q1～Q5 未签认，不能用合成结果判定产品指标。
4. 发现旧授权生效、错误确认、重复动作、无界积压或未解释差异，停止受影响路径并保留最小输入。变更依 V1.0 评估确认。仅使用公开合成输入，不合并、关闭历史 PR、进入实板、固件、无线、部署或发布。
