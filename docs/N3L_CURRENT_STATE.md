# N3-L 当前状态与开发基线审计

2026-12-13 · [总体计划 V1.0](N3L_MASTER_PLAN.md) · [里程碑](N3L_MILESTONES.md) · [验收](N3L_ACCEPTANCE.md) · [风险](N3L_RISK_REGISTER.md) · [变更](N3L_CHANGELOG.md)

**当前 M4，已完成 DESIGN-01，下一项 DESIGN-02 尚未启动。** 首先复现 R01，再验证有界回执分发、身份认证及路径授权。新对话请核对 [交接 PR #21 的最新文件](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/blob/docs/design-02-handoff/docs/N3L_DESIGN_02_HANDOFF.md)，不要从旧 main 或文档分支直接修改源码。

## 进度账

| 里程碑 | 计入项 | 贡献 | 依据与缺口 |
| --- | ---: | ---: | --- |
| M1 | 4/5 | 4.00 | 已有公开范围与架构，Q1～Q5 未签认 |
| M2 | 14/14 | 10.00 | SIM-01～14 主机证据齐备 |
| M3 | 5/5 | 15.00 | CORE-01～05 主机分支验证完成 |
| M4 | 1/6 | 1.67 | 完成专项评审与反例，尚无正式多事务分发器 |
| M5～M8 | 0/24 个基本工作包 | 0.00 | 公开仓库没有足以判定硬件、产品、系统或现场通过的证据 |

工程覆盖 = 5 × 4/5 + 10 + 15 + 10 × 1/6 ≈ **30.7%**。按整数展示约 31%。本轮计划和文档不增加功能分。余下 5 个设计子阶段及 24～39 个后续子阶段，参考 8～19 周，未计外部等待。与首次估算相比区间不变。没有核查其他仓库，不对其实际进度作推断。

## 审计快照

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
