# N3-L 项目开发交接文档 V2.0

2026-12-12 · 公开版 · SIM-01～SIM-14 及 CORE-01～05 已完成主机分支开发。合入状态须实时核对。

## DESIGN-01 专项评审进度

design/protocol-01-review 从 #19 的 e56bf7e 建立。先读[协议与工程评审](DESIGN_01.md)，复核 [DESIGN-01 PR](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pulls?q=is%3Apr+head%3Adesign%2Fprotocol-01-review) 的 head、CI 与依赖。本阶段只新增合同和主机检查，保留 v1 与现有实现。已复现多事务逐个试匹配会提前消耗共享窗口的风险，当前须按键唯一分发或按节点串行。下一步建议在独立分支验证回执分发与认证边界，尚未批准正式线上格式、实板、固件、合并或发布。下文为历史记录。

## CORE-05 分支进度（历史记录）

feature/core-05-differential 从 #18 的 d9824e2 建立。先读[综合复审](CORE_05.md)和[执行计划](CORE_PLAN.md)，核对 [CORE-05 PR](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pulls?q=is%3Apr+head%3Afeature%2Fcore-05-differential)、当前 main、前序 PR、head 和 CI。按 [README](../README.md) 复现。Python 参考 f935972，队列统计修正 45dabe8，完整差异测试 57ff0ca。新调用方注意区分已完成尝试和仍在服记录。

现有五阶段计划到此结束。后续建议先做主机侧协议和存储设计复审，明确身份认证、计数耗尽、时钟同步、采样兼容和恢复合同。未授权合并、发布、固件或台架工作。继续保持公私隔离。下文各阶段为历史快照。

## CORE-04 分支进度（历史记录）

feature/core-04-transactions 从 #17 的 992ced9 建立。[CORE-04](CORE_04.md) 加入单节点有界采样、控制事务、多记录内存账本及中断重放。按 [README](../README.md) 复现。核对 [CORE-04 PR](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pulls?q=is%3Apr+head%3Afeature%2Fcore-04-transactions) 的实际 head、CI 与依赖，再为 CORE-05 单独建分支和 PR。下一项按 [执行计划](CORE_PLAN.md) 扩大跨语言逐帧、逐消息、逐回执及峰值对照，复审硬件前置条件。真实掉电、身份认证与现场容量仍未验证。继续限定公开主机开发。

## CORE-03 分支进度（历史记录）

feature/core-03-routing 从 #16 的 d191ff7 建立。[CORE-03](CORE_03.md) 实现单节点选路、故障接替、网关视图、重启和路径准入。按 [README](../README.md) 配置主机依赖并复现。核对 [CORE-03 PR](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pulls?q=is%3Apr+head%3Afeature%2Fcore-03-routing) 的 head、CI 及前序依赖。下一阶段另建 CORE-04 分支及 PR，按 [计划](CORE_PLAN.md) 验证有界调度、断连补发、命令事务和模拟存储。沿用先验路径再更新窗口的顺序。启动号和来源仍需调用者保证可信，未进入硬件开发。

## CORE-02 分支进度（历史记录）

feature/core-02-frames 从 #15 的 777378f 建立。[CORE-02](CORE_02.md) 已加入 v1 编解码、接收流恢复和共享会话窗口，测试命令见 [README](../README.md)。先核对 [CORE-02 PR](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pulls?q=is%3Apr+head%3Afeature%2Fcore-02-frames) 的实际提交、CI 及前序依赖。下一阶段另建 CORE-03 分支及 PR，按 [执行计划](CORE_PLAN.md) 对照选路、健康、启动号和路径版本轨迹，接入可信路径判定。仍限主机合成输入。

## CORE-01 分支进度（历史记录）

本分支 feature/core-01-foundation 从 #14 的 f935972 建立。[原交接 V2.0](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/blob/9acd80eb1e478c8ae683b57b0a3a6b48dc706045/docs/N3L_CORE_01_HANDOFF.md) 单独保存在 9acd80e。下文启动指令、基线、清单和环境描述保留为开工快照。

本阶段已加入[执行计划](CORE_PLAN.md)、[接口合同](CORE_01.md)、C++17 主机静态库、CTest 与只读 CI。按 [README](../README.md) 复现。核对 [CORE-01 PR](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pulls?q=is%3Apr+head%3Afeature%2Fcore-01-foundation) 的实际 head、检查与依赖状态后，再从包含本阶段成果的提交另建 CORE-02 分支和 PR。下一项为 v1 向量、流恢复及窗口。未进入固件或硬件阶段。

## 一、新对话启动指令

> 继续 N3-L 项目，进入 CORE-01，正式开始 C++17 通信核心源码开发。先阅读本交接文档和下列公开资料，核对云环境、GitHub 仓库、依赖 PR 和最新提交。先完善 CORE-01～05 执行计划，再完成 CORE-01 工程、公共接口、主机测试及 CI。保留 Python 模拟器作为长期行为参考。只修改公开仓库，每个阶段使用独立分支和 PR。完成测试、提交、推送与 PR 后核实 CI。未经授权不得合并历史 PR、接入实板或开展固件开发。

## 二、资料与隔离边界

在 [Greenhouse-LoRa-Core](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core) 中依次阅读：

1. [开发约定](../AGENTS.md)、[项目说明](../README.md)及[前期交接](N3L_HANDOFF.md)。
2. [架构设计](architecture.md)及[模拟执行计划](SIMULATION_PLAN.md)。
3. [SIM-14 综合评审](SIM_14.md)，这是 CORE-01～05 的直接依据。
4. [v1 帧格式](SIM_07.md)、[标准向量](../tests/vectors/sim07.json)和[组合回归测试](../tests/test_integration.py)。

公开仓库独立开发、编译和测试，仅使用合成数据、虚构节点及公开资料。不导入其他项目的源码、历史、文档、真实业务数据、设备标识、网络配置或凭据。CI 不依赖生产权限或设备。产品工程以后单向引用审核通过的通信核心。其他仓库及发布归档不在本任务范围内。

## 三、基线与分支

交接时 main 为 `335cf084c0813a841651e89323bfac3a4a8963a2`，PR #1～#14 均开放。完整模拟成果位于 `feature/sim-14-review` 的 [f935972](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/f9359724d82418aba3f0b1dcbc309cfb9b9d20aa)，见 [PR #14](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/14) 和 [177 项测试的 CI](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48987511733)。当时工作区干净，尚未创建正式 C++ 工程或实板固件。

**不要直接从缺少模拟成果的旧 main 开始。** 先复核实时状态。若 #14 仍在上述提交且未合并，可在干净工作区从完整基线创建分支。若已合入或后续有变更，先比对内容及 CI，保留后续有效工作。已有开发分支时先检查再续接。

```sh
git status -sb
git remote -v
git fetch origin
git rev-parse HEAD
gh pr list
gh pr view 14 --json state,headRefOid,statusCheckRollup
```

仅在上述基线条件成立且分支尚不存在时执行：

```sh
git switch -c feature/core-01-foundation f9359724d82418aba3f0b1dcbc309cfb9b9d20aa
```

建议 PR 标题为「CORE-01 · N3-L C++17 通信核心工程、公共接口与主机测试框架」。注明前序依赖、基线和本阶段独立提交，避免把累计变更当成本阶段新增成果。

## 四、目标架构

目标平台为 ESP32-C6 和通过 UART 连接的 EWM22M-400T22S 模组。固定监测节点采用单跳双向通信，支持多个候选网关、休眠、唤醒和监听窗口。

节点自主选路。每节点同一时刻只接受一条有效业务路径。多个网关可参与发现，健康路径保持，失效才接替，原网关恢复不抢占。上报采用错峰、有限退避、有界队列、断连暂存及错峰补发。控制命令与采样分别处理。跨网关重试沿用原编号和有效期，过时请求与回执失效。区分已确认、结果未知、未发送和发送前过期，重启后不盲目重做未决动作。

## 五、模拟成果和源码对应关系

[Python 模拟器](../simulator)和[测试](../tests)长期保留。虚拟信道、能耗预算和容量压测继续作为主机工具。

| 阶段 | 已验证内容及参考源码 | 后续对应 |
| --- | --- | --- |
| SIM-01 | 网关选择 selection.py | CORE-03 |
| SIM-02 | 健康评估与自动接替 health.py | CORE-03 |
| SIM-03 | 并发、碰撞及有限退避 channel.py | CORE-04 调度参考 |
| SIM-04 | 休眠、唤醒与监听 listening.py | CORE-03/04 |
| SIM-05 | 时间及能源预算 energy.py | 主机参考 |
| SIM-06 | ACK、超时与幂等 transactions.py | CORE-04 |
| SIM-07 | 编解码、CRC 与去重 frames.py | CORE-02 |
| SIM-08 | 串口拆分、粘包与忙状态 uart.py | CORE-02/04 |
| SIM-09 | 容量与长时模拟 capacity.py | 主机参考 |
| SIM-10 | [准入评审与四个反例](SIM_10.md) | 回归依据 |
| SIM-11 | 有界暂存与补发 buffering.py | CORE-04 |
| SIM-12 | 执行记录和重启恢复 recovery.py | CORE-04 |
| SIM-13 | 路径版本和准入 authority.py | CORE-03/04 |
| SIM-14 | 综合回归与接口复审 | CORE-01～05 |

### 关键实验结果

[SIM-09](SIM_09.md) 共 30 组 24 小时虚拟实验，生成 457,920 条上报。另选两组回放 7 天和 30 天。

| 发送端＋网关 | 同步送达率 | 错峰送达率 |
| --- | ---: | ---: |
| 1＋1 | 99.24% | 99.24% |
| 5＋1 | 96.22% | 99.24% |
| 10＋1 | 86.42% | 99.24% |
| 19＋1 | 59.84% | 99.23% |
| 18＋2 | 63.08% | 99.85% |

- [SIM-11](SIM_11.md) 在 19＋1、48 小时、跨午夜断连 10 分钟、每节点容量 16 的三种子合计中，立即补发送达 167/570，错峰补发 570/570。碰撞尝试由 1,431 降至 96。错峰组仍有两条实时消息失败。
- [SIM-12](SIM_12.md) 六组恢复及五个进程中断位置均未重复执行。已完成返回原回执，三组未决保持 unknown，需要外部核实。
- [SIM-13](SIM_13.md) 验证独立视图、回切和重启。SIM-14 共 177 项测试通过，17 份 CSV 逐字节复现。所有结果仅适用于合成条件，不能推算真实距离、容量、功耗或设备寿命。

## 六、协议与接口约束

v1 主机参考格式采用大端序，Magic 为 0x47 0x4C，版本 1，总长 39～128 字节，固定开销 37 字节，节点名为 1～32 字节严格 UTF-8。发送会话、帧序号、命令编号为无符号 32 位，尝试轮次为无符号 16 位。去重窗口覆盖 64 个序号位置。校验采用 CRC-32/ISO-HDLC。

接收顺序应为字节流恢复、完整帧解析及 CRC、方向和可信来源及路径核验、会话核验及共享去重窗口更新、有效期及账本检查、执行或返回缓存。**先验路径再更新窗口**，避免旧网关占用合法副本的序号。确认还须核对当前轮次、超时及终态。

v1 尚未定义身份认证、网关与路径元数据的线上传输、通用采样帧、时钟同步、计数器耗尽处理、实际持久化格式及协议升级方案。区分发送会话、节点启动号和路径版本。CRC 不提供认证。CORE-01 保留扩展空间，不擅改现有 v1 字节格式。

## 七、正式开发计划

| 阶段 | 交付物与验收条件 |
| --- | --- |
| CORE-01 | 主机工程、公共类型、时钟、存储和测试入口，无板级 SDK 可独立编译测试 |
| CORE-02 | v1 编解码、流解析、会话及去重，逐字节匹配标准向量 |
| CORE-03 | 网关选择、健康管理、故障切换及版本，与 Python 选路轨迹一致 |
| CORE-04 | 有界队列、退避、离线补发、事务及模拟存储，复现异常及恢复场景 |
| CORE-05 | Python 和 C++ 差异测试，逐帧、逐消息、逐回执和峰值对照，复审硬件前置条件 |

## 八、CORE-01 工作清单

建议采用 C++17、CMake、CTest 和 Linux 主机编译。拟议目录可根据实际接口调整。

```text
CMakeLists.txt
include/greenhouse_lora/
    types.hpp  status.hpp  clock.hpp  storage.hpp  version.hpp
src/
tests/cpp/
tests/vectors/sim07.json
simulator/
docs/CORE_PLAN.md
docs/CORE_01.md
.github/workflows/core.yml
```

- [ ] 完善 CORE-01～05 执行计划，先写接口合同、边界用例和预期行为。
- [ ] 建立可独立链接的通信核心库、统一命名空间及可独立包含的公共头文件。
- [ ] 定义节点、网关、命令、会话、序号和时间类型，明确整数宽度、资源所有权、生命周期、错误码及状态返回方式。
- [ ] 定义可替换单调时钟和执行记录存储接口，提供主机模拟时钟与测试存储，验证边界和错误路径。
- [ ] 用独立主机测试程序验证配置、构建、链接和运行，不依赖 ESP-IDF、板级 SDK 或设备。
- [ ] 在 GitHub Actions 中增加 C++ 构建及测试，保留 Python 基线。使用普通托管 Linux、只读权限、有限超时和取消过期运行。
- [ ] 更新 README、阶段说明与交接文档，检查公开内容，提交独立 PR 并确认对应 SHA 的 CI。

## 九、云端环境及验证命令

交接时 Linux 云环境可用，Git、GitHub CLI、Make、G++ 14.2.0 和 Python 3.12.14 可用。CMake 与 CTest 当时未在 PATH 中找到。环境可能重建，先重新检查，缺失时优先在独立工具环境安装并确认版本。

```sh
g++ --version
cmake --version
ctest --version
python3 --version
python3 -m unittest discover -s tests -v
```

以下命令在 CORE-01 创建工程后运行，交接时尚未执行 C++ 构建。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure --no-tests=error
git status -sb
git diff --check
git diff --cached --check
```

## 十、停止边界与汇报

暂不开发 ESP32-C6 固件，不连接无线模组、不发射、不进行现场调试或生产部署。保留历史模拟器、实验数据和向量。不要自行合并、关闭前序 PR。发现重复执行、无界积压、旧路径影响有效窗口或未解释的差异时，先定位再推进相关模块。

阶段结束时中文汇报交付内容、主要源码文件、分支和提交 SHA、PR、C++ 编译与测试、Python 回归、实际 CI 链接及结论、设计取舍、未验证假设和下一阶段建议。
