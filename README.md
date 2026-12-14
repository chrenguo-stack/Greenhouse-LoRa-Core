# Greenhouse LoRa Core

面向固定环境监测节点的 LoRa 通信组件与主机端模拟实验。目标平台为 ESP32-C6 和 UART 接口的 EWM22M-400T22S。

本仓库独立维护通用链路模型、模拟器、测试和公开示例。初期先验证网关选择与故障恢复，再逐步验证串口驱动及无线收发。模拟结果只描述设定的输入条件，不代表实测覆盖、时延、续航或可用性。

## 协作边界

- 仅使用虚构节点、合成数据和公开技术资料。代码、构建日志、测试输入与输出均按公开内容审查。
- 测试可独立运行，无需访问其他项目、生产网络、设备或私有凭据。
- 本仓库不提供生产固件、设备绑定服务、部署镜像或签名材料。
- 发布前应明确许可及第三方依赖条款。当前未授予额外的开源许可。

## 开发入口

先读[总体计划 V1.0](docs/N3L_MASTER_PLAN.md)、[当前状态与证据](docs/N3L_CURRENT_STATE.md)和[里程碑退出条件](docs/N3L_MILESTONES.md)。[验收矩阵](docs/N3L_ACCEPTANCE.md)、[风险登记](docs/N3L_RISK_REGISTER.md)及[变更记录](docs/N3L_CHANGELOG.md)用于阶段复审。

首版按 [Q-V1.1](docs/N3L_Q_V1_1.md) 验收（Codex 线，2 个网关、最多 8 个子节点；10 节点保留为压力对照）。`[AGY]` 独立变更分支见 [CR-02 / Q-V1.2](docs/N3L_Q_V1_2.md)、[DESIGN-03 无 RTC 控制节点认证授时（TS1）](docs/DESIGN_03_TIME_SYNC.md)（`ctest --test-dir build -R "^design[.]time_sync$" -V`）、[DESIGN-05 Q-V1.2 主机基线对照](docs/DESIGN_05_QV12.md)（`ctest --test-dir build -R "^qv12[.]baseline$" -V`）、[DESIGN-06 Q-V1.2 无板收口复审](docs/DESIGN_06_QV12_REVIEW.md)（M4 通过 6/6）与 [M5 实板台架与 EWM22M 驱动](docs/M5_BENCH_PLAN.md)（已获 M5 授权，分支保持不合入 `main`，`ctest --test-dir build -R "^m5[.]ewm22m$" -V`）。

最新见 [DESIGN-05 确认回传与静默检查](docs/DESIGN_05_RECEIPT_WINDOW.md)，构建后用 `ctest --test-dir build -R "^receipts[.]window$" -V` 复核。

前序见 [DESIGN-04 可靠确认与清账](docs/DESIGN_04_RECEIPTS.md)，构建后用 `ctest --test-dir build -R "^samples[.]receipts$" -V` 复核。

前序见 [DESIGN-02 双端撤销](docs/DESIGN_02_REVOCATION.md)，构建后用 `ctest --test-dir build -R "^design[.]revocation$" -V` 复核。

上次出口见 [DESIGN-06 无板收口复审](docs/DESIGN_06_Q11_REVIEW.md)。按 [Q-V1.1](docs/N3L_Q_V1_1.md) 复核后 M4 暂缓，未进入 M5。

前序见 [DESIGN-05 分次探测与实测准备](docs/DESIGN_05_PROBE_YIELD.md)和[空白记录表](docs/N3L_BENCH_EVENTS.csv)，构建后用 `ctest --test-dir build -R '^probes[.]yield$' -V` 复核。

前序见 [DESIGN-05 控制节点与采集节点的负载差异](docs/DESIGN_05_ROLES.md)，构建后用 `ctest --test-dir build -R '^roles[.]' -V` 复核。

前序见 [DESIGN-05 业务与探测复用](docs/DESIGN_05_REUSE.md)，构建后用 `ctest --test-dir build -R '^(design[.]gateway|evidence[.]reuse)$' -V` 复核。

前序见 [DESIGN-05 八节点与十节点对照](docs/DESIGN_05_SCALE.md)，构建后用 `ctest --test-dir build -R "^scale[.]" -V` 复核。

前序见 [DESIGN-05 接替排队与探测成本](docs/DESIGN_05_HANDOVER.md)，构建后用 `ctest --test-dir build -R "^handover[.]" -V` 复核。

前序见 [DESIGN-05 节点唤醒与网关故障发现](docs/DESIGN_05_WAKE.md)，构建后用 `ctest --test-dir build -R "^wake[.]" -V` 复核。

前序见 [DESIGN-05 存储与资源预算](docs/DESIGN_05_STORAGE.md)，构建后用 `ctest --test-dir build -R "^storage[.]" -V` 复核。

采样整改见 [DESIGN-04 重启批号与有效包长](docs/DESIGN_04_CONTINUITY.md)。构建后用 `ctest --test-dir build -R "^samples[.]" -V` 复核。[历史 DESIGN-06 复审](docs/DESIGN_06_REVIEW.md)仍暂缓。原传输对照见 [DESIGN-05 转发开销](docs/DESIGN_05_FORWARDING.md)。来源整改见 [DESIGN-02 网关来源证明](docs/DESIGN_02_GATEWAY.md)。严格模式仅用于主机验证。

上轮见 [DESIGN-06 无板出口评审](docs/DESIGN_06.md)、[原首版目标](docs/N3L_Q_V1.md)及[台架资料审查](docs/N3L_BENCH_REVIEW.md)。M4 暂缓，未启动 M5。构建后用 `ctest --test-dir build -R "^exit[.]" -V` 复核。

[DESIGN-04 采样合同](docs/DESIGN_04.md)覆盖认证和兼容。[采样端点](include/greenhouse_lora/samples.hpp)按 UTF-8 名称和项数核算认证包长。NS 的 128 字节上限仅用于主机试验。控制使用 [D2 分发器](docs/DESIGN_02.md)，实验控制包可达 150 字节。[恢复账本](docs/DESIGN_03.md)需显式接入，限定 Linux 单写者主机。

## 历史阶段资料

请先看[SIM-01～SIM-14 执行计划](docs/SIMULATION_PLAN.md)，核对依赖、验收用例和各阶段 PR。

核心阶段记录见 [CORE 交接](docs/N3L_CORE_01_HANDOFF.md) 和 [CORE-01～05 执行计划](docs/CORE_PLAN.md)。[早期交接](docs/N3L_HANDOFF.md)保留模拟阶段的验收依据。

## DESIGN-01 协议与工程设计专项评审

[设计合同、反例与验证路线](docs/DESIGN_01.md)记录回执分发、认证、时钟、恢复、采样与混合负载的边界。多个控制事务共用回执窗口时，须先按命令键唯一分发，禁止逐个事务试匹配。主机测试使用合成数据，候选封装仍待验证。构建后用 `ctest --test-dir build -R '^design[.]' -V` 重放专项检查。

## CORE-05 跨语言差异测试与综合复审

[复审报告](docs/CORE_05.md)记录帧、选路、事务与九组 48 小时虚拟上报的对照结果。ReportState 的 attempts 统计已完成尝试，in_service 标识仍在服的样本，saved 只在实际暂存时设置。按下方命令构建后，运行 `ctest --test-dir build -R differential -V --no-tests=error` 可单独重放本阶段。硬件验证仍待另行评审。

## CORE-04 有界采样与控制事务

[调度、恢复合同与回归结果](docs/CORE_04.md)说明两类业务的边界。周期采样使用 [ReportQueue](include/greenhouse_lora/reports.hpp)。控制命令使用 [Transaction、Executor 和 MemoryJournal](include/greenhouse_lora/transactions.hpp)，通过当前路径及会话窗口核验，未决命令不自动重做。只模拟保留内存的执行端重启。

## CORE-03 节点选路及路径准入

[选路合同与复现方法](docs/CORE_03.md)覆盖健康保持、故障接替、重启与旧路径拒绝。[Router](include/greenhouse_lora/routing.hpp) 使用可信的合成探测及来源，按节点维护版本。主机端依赖 OpenSSL 开发包（Ubuntu 的 libssl-dev），选路使用 libcrypto 计算排序摘要。

## CORE-02 主机帧与接收窗口

[接口与回归说明](docs/CORE_02.md)覆盖 v1 编解码、流恢复、会话登记和 64 个序号位置的去重。运行下方 CTest 时，Python 3.10+ 标准库读取原始 [SIM-07 向量](tests/vectors/sim07.json)。关闭测试后库可单独构建，无 Python 运行时依赖。

## CORE-01 主机库

当前主机构建需要 Linux、CMake 3.20+、支持 C++17 的编译器和 OpenSSL 开发包。测试另需 Python 3.10+。无需板级 SDK。静态库 greenhouse_lora 提供[公共类型、时间与执行记录接口](docs/CORE_01.md)。下列命令在仓库根目录执行。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD=17
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure --no-tests=error
python3 -m unittest discover -s tests -v
```

只构建库时在配置命令追加 `-DBUILD_TESTING=OFF`。Python 模拟器继续作为独立行为参考。

从一个节点、两个可选网关开始，比较链路稳定性与故障接替。参与开发前请先阅读仓库内的协作说明，并在变更中注明模型假设与验证范围。

## SIM-03 共享信道实验

运行 `python3 -m simulator.uplink_demo` 比较同步上报、固定重试、分散退避和错峰上报。参见[输入约定、轨迹和结果](docs/SIM_03.md)。

## SIM-04 监听与接替

运行 `python3 -m simulator.listening_demo` 对比不同唤醒策略的送达数、收到过的节点数和恢复时间。参见[监听实验和复现方法](docs/SIM_04.md)。

## SIM-05 通信时间和能量

运行 `python3 -m simulator.energy_demo` 重放 24 组实验。参见[计量约定、能耗和供电算例](docs/SIM_05.md)及[结果 CSV](docs/SIM_05_results.csv)。时间和功率使用合成参数。

## SIM-06 双向事务

运行 `python3 -m simulator.transaction_demo` 对比请求、确认和故障重试。参见[事务约定、接替轨迹与验证边界](docs/SIM_06.md)及[汇总 CSV](docs/SIM_06_results.csv)。

## SIM-07 帧格式与去重

运行 `python3 -m simulator.frame_demo` 重放跨网关转发、命令重试和启动会话变更。参见[字节格式与接收规则](docs/SIM_07.md)及[固定测试向量](tests/vectors/sim07.json)。

## SIM-08 模拟 UART 与 AUX 忙状态

运行 `python3 -m simulator.uart_demo` 重放分段、噪声、坏帧和队列超时。参见[接口与实验说明](docs/SIM_08.md)及[十步轨迹](docs/SIM_08_trace.csv)。

## SIM-09 容量与长时稳定性

运行 `python3 -m simulator.capacity_demo --output /tmp/sim09-review` 重放 30 组 24 小时虚拟实验。参见[逐节点指标、最差轨迹与 7 天和 30 天扩展结果](docs/SIM_09.md)。

## SIM-10 准入评审

[评审报告](docs/SIM_10.md)汇总九阶段证据、四组边界对照和台架停止条件。通用无线队列缺少容量上限，建议先在主机模拟中验证过载与断连恢复。

## SIM-11 有界无线队列与断连暂存

运行 `python3 -m simulator.buffering_demo` 复现[过载、跨午夜断连和错峰补发对照](docs/SIM_11.md)。原信道保留为基线。

## SIM-12 命令重启恢复

运行 `python3 -m simulator.recovery_demo` 重放[五个中断位置和确认丢失](docs/SIM_12.md)。主机文件记录未决与完成状态，未决命令不会自动重做。

## SIM-13 多网关状态与旧路径失效

运行 `python3 -m simulator.authority_demo` 重放[分歧、回切及重启](docs/SIM_13.md)。由节点核对当前网关、启动号和路径版本。

## SIM-14 综合回归与准入复审

运行 `python3 -m unittest discover -s tests -p test_integration.py -v` 检查路径、帧窗口、重启与补发的组合行为。[复审报告](docs/SIM_14.md)列出风险、C++ 接口及 CORE-01～05 规划。

## 运行选择模型

在仓库根目录使用 Python 3.10 或更高版本，无需安装其他依赖。

```sh
python3 -m unittest discover -s tests -v
```

参阅 [设计与验证路线](docs/architecture.md) 和 [开发约定](AGENTS.md)。可在主机上[重放网关失效与接替](docs/architecture.md#重放接替)。
