# N3-L · DESIGN-02 交付与后续入口

2026-12-13 · [原交接 V1.1](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/blob/1a2c58d346bece97af0aed16c31278c7bd8b9793/docs/N3L_DESIGN_02_HANDOFF.md) · [总体计划 V1.0](N3L_MASTER_PLAN.md) · [状态](N3L_CURRENT_STATE.md) · [阶段报告](DESIGN_02.md)

- 仅使用公开 Greenhouse-LoRa-Core 和合成数据。[#23](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/23) 为 feature/design-02-ack-auth，继承 #22 的 ced9e56，目标 main，包含历史累计差异。[本阶段增量](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/compare/ced9e567640a0f615ad187d90e002fd6e79eebe5...feature/design-02-ack-auth)。规划、交接及历史 PR 保留原状。
- 新对话先读 AGENTS.md、里程碑、验收、风险、变更及 DESIGN-01/02。重查可见性、工作区、远端、main、#20～23、最新 head 与 cpp/model。核对祖先和完整源码，保留既有工作。以同时含规划和已验证实现的最新提交另建独立分支和 PR，禁止在历史分支续写。
- 本次止于 A1/A2 主机证据。继续使用 Dispatcher，禁止轮询多个旧 ack。新会话和密钥代次需独立可信登记；不能用业务输入恢复撤销。账本、发送高水位、命令高水位、启动与时间均未证明进程恢复安全。超过 128 字节的实验包未获设备准入。
- 下项 DESIGN-03 尚未启动。获准后先写 A3/A4 合同与失败测试，再处理可信时间、计数耗尽和可重开账本。保留五个中断点、丢确认、损坏、满盘、未决不重做及已完成原时刻。遇到重复执行、旧路径占窗、错误确认或未解释差异先停止受影响路径并留最小输入。变更按 V1.0 评估确认。不得自行进入实板、固件、部署、合并或发布。
