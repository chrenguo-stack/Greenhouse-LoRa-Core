# N3-L · DESIGN-03 交付与 DESIGN-04 入口

2026-12-13 · [总体计划](N3L_MASTER_PLAN.md) · [状态](N3L_CURRENT_STATE.md) · [里程碑](N3L_MILESTONES.md) · [验收](N3L_ACCEPTANCE.md) · [风险](N3L_RISK_REGISTER.md) · [变更](N3L_CHANGELOG.md)

本次止于 [DESIGN-03](DESIGN_03.md) A3、A4 主机验证。[PR #24](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/24) 使用 feature/design-03-time-recovery，承接 #23 的 3d0d2d2。因工作流面向 main，审阅时使用[独立增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/3d0d2d2fee86edb33e9c19459489e3a96f215816...feature/design-03-time-recovery)。

1. 下一轮先核对 AGENTS.md 和上列计划，检查公开仓库、工作区、main、#23～24、候选 head、祖先与对应 CI。保留用户已有工作。若依赖未变，从最新完整且通过验证的提交另开分支和 PR。
2. 保留 [DESIGN-02](DESIGN_02.md) 的认证与唯一分发入口。Recovery 仅演示单写者进程恢复，可信时间、独立防回滚设施和预留区间使用均需外部保证。未决保留，状态不明禁止清空重试。
3. 下一项 DESIGN-04 尚未执行。获准后围绕 A5 先写合同与失败向量，验证采样身份、缺测与零值、负值和极限、字典冲突、类型隔离、版本协商、拒绝和受控回退。按完整认证开销核算长度，保留原 v1 和 Python 参考。不得把 128 字节、实验封装或预算算例直接定为设备能力。
4. 遇到旧授权占窗、错误确认、重复动作或未解释差异，停止受影响路径并留存输入。变更先评估确认。只用本公开仓库和合成输入，不合并、关闭历史 PR，不进入实板、固件、无线、部署或发布。
