# N3-L 项目开发交接 · DESIGN-02

2026-12-13 · 公开版 · **DESIGN-01 已完成主机评审，DESIGN-02 尚未开发。** 本文是新对话入口。旧交接中的 CORE-01 启动指令仅供历史追溯。

## 1. 新对话启动指令

> 继续 N3-L 项目，进入 DESIGN-02。请先阅读本文和 DESIGN-01 评审，核对云环境、公开仓库、main、PR #20、最新提交和 CI。先重放多事务 ACK 误分发反例，再在独立开发分支实现有界的回执唯一分发，开展身份认证与路径授权边界的主机原型验证。先写合同和失败测试，再实现和回归。只使用公开仓库及合成数据，保留 v1 和 Python 参考。完成文档、提交、推送、独立 PR 及对应 SHA 的 CI 核验。不得合并或关闭历史 PR，不访问其他项目，不进入实板、固件或部署工作。

## 2. 先确认从哪里继续

唯一工作仓库为 [chrenguo-stack/Greenhouse-LoRa-Core](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core)。交接时仓库为公开，PR #1～#20 均开放。分支验证通过与合入 main 分开记录。

| 交接时对象 | 依据 |
| --- | --- |
| main | [335cf08](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/335cf084c0813a841651e89323bfac3a4a8963a2)，缺少后续模拟、C++ 核心与评审 |
| CORE-05 | [PR #19](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/19) · e56bf7e · [CI](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48994171325) |
| DESIGN-01 完整源码基线 | [PR #20](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/20) · design/protocol-01-review · [232110d7132814ad80a5d6957f3a572eb92d7bd8](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/232110d7132814ad80a5d6957f3a572eb92d7bd8) |
| DESIGN-01 验证 | [CI 48995237005](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/actions/runs/48995237005) 的 cpp 和 model 成功。上阶段本地 CTest 21/21、Python 177/177。交接时重跑 design 两项通过 |
| 本文 | docs/design-02-handoff 从 232110d 单独建立，仅新增本文。勿在文档分支上开发。新分支若需文件内引用本文，使用固定提交的 GitHub 链接，或显式带入文档 |

先检查工作区、远端及真实依赖状态。云环境可能重建，预置检出可能只有默认分支。

```sh
git status -sb
git remote -v
gh repo view --json nameWithOwner,visibility,defaultBranchRef
git ls-remote --heads origin
gh pr list --state open --limit 100
gh pr view 20 --json state,baseRefName,headRefName,headRefOid,statusCheckRollup
git fetch origin refs/heads/main:refs/remotes/origin/main
```

仅当 #20 仍在该提交且未合并、工作区干净、远端及本地均无 DESIGN-02 开发分支时，执行下列命令。检查远端地址确属上述公开仓库。若已有开发分支，先看其提交和差异再续接。若 #20 已变更或合入，先比对文件、依赖和 CI，保留更新的有效成果，不能按旧 SHA 覆盖。不要重置已有工作。

```sh
git fetch origin refs/heads/design/protocol-01-review:refs/remotes/origin/design/protocol-01-review
git rev-parse origin/design/protocol-01-review
git branch --list '*design-02*'
```

确认输出与上表一致，并再次确认分支未占用后创建独立分支，名称建议如下。

```sh
git switch -c feature/design-02-ack-auth 232110d7132814ad80a5d6957f3a572eb92d7bd8
```

## 3. 阅读顺序与代码入口

1. [AGENTS.md](../AGENTS.md)、[README](../README.md)、[DESIGN-01 合同与反例](DESIGN_01.md)。历史进度见 [CORE 交接](N3L_CORE_01_HANDOFF.md) 和 [CORE-05 差异复审](CORE_05.md)。
2. [最小探针 route_ack](../tests/cpp/design_review.cpp)、[Transaction 与 Executor](../src/transactions.cpp)、[公共接口](../include/greenhouse_lora/transactions.hpp)。注意目前 Executor 直接依赖内存账本。
3. [Router::admit / receive](../src/routing.cpp)、[ReceiveWindow::receive](../src/window.cpp)、[帧解析](../src/frames.cpp)、[v1 字段与会话](SIM_07.md)及[固定向量](../tests/vectors/sim07.json)。
4. [组合回归](../tests/cpp/operations.cpp)、[协议差异测试](../tests/cpp/diff_protocol.py)、[Python 事务](../simulator/transactions.py)、[路径授权](../simulator/authority.py)和[旧路径反例](../tests/test_integration.py)。

## 4. 第一件事 · 复现同一回执被错误事务消耗

主机依赖为 CMake/CTest 3.20+、C++17、OpenSSL 开发包及 Python 3.10+（含 sqlite3）。交接环境为 Linux x86-64、G++ 14.2。若 PATH 缺少工具，先检查仓库外的 /workspace/work/cmake/bin，存在时可在 Bash 中执行 `source /workspace/work/cmake/bin/activate`。不要把工具环境、构建目录或日志提交到仓库。

```sh
g++ --version
cmake --version
ctest --version
python3 --version
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD=17
cmake --build build --parallel 2
ctest --test-dir build -R '^design[.]' -V --no-tests=error
```

同一节点 n 经 A，在第 5 步发出编号 1、2 两条命令，超时为 6 步，有效期 [5,20)。第 7 步收到编号 2 的合法回执，执行时刻 6，回执会话 2、序号 9、轮次 1。两次试验独立初始化。

| 输入方式 | 232110d 观察结果 | 原因 |
| --- | --- | --- |
| 先交给事务 1，再交给事务 2 | sequential_ack=0 | 事务 1 先调用共享窗口，随后才因命令不匹配拒绝。事务 2 收到的是重复帧 |
| 无状态预览并按命令键找到事务 2，先送错误来源 B，再送正确来源 A | by_id_ack=1 | 错误来源未推进窗口，合法回执只交付目标事务，事务 1 仍等待 |

**探针通过只证明已复现并有可行对照。** 探针中的两项局部映射尚未成为通用库接口。旧失败值仅作诊断，不要把未来必须失败写成断言。临时接入时同节点串行，或按唯一键预分发，禁止遍历事务调用 ack。

## 5. DESIGN-02 实施与验收

### A. 回执唯一分发

- 先在拟议的 docs/DESIGN_02.md 写明事务归属、容量、对象生命周期、注销和错误结果。在 tests/cpp 增加仅使用公共入口的失败用例，再实现。建议分发器按控制域、逻辑控制方和节点隔离，命令编号在该作用域内唯一。网关、帧序号和尝试轮次不进入逻辑命令键。
- 只读解析可用于限额内的归属查找，不得仅凭帧内字段授权。每个节点、方向和逻辑发送方共用已登记的会话及去重窗口。所有候选网关共享同一历史。每帧最多提交一次，禁止先登记序号再调用会再次登记的旧 ack。可拆出仅处理已验证回执的内部逻辑，避免向外暴露绕过准入的入口。
- 错方向、来源、节点、启动号、路径版本或会话不得污染窗口。核对完整原命令、当前轮次、执行时刻、有效期、超时及终态。恰好超时的合法 ACK 先于超时结算，恰好过期则过期优先。已完成终态不可重开。
- 登记满额显式拒绝，不能逐出在途事务。重复键不得覆盖原对象。注销或对象销毁后不得保留悬空引用。迟到及未知编号不得创建事务。因回执缺失进入 unknown 时，不得换号盲目重做。

### B. 认证与路径授权主机原型

- 先明确单逻辑控制方、节点、转发网关的信任边界。分别证明端到端命令或回执的真实性，以及上一跳来源与当前路径的一致性。仅认证报文中自报的网关号无法证明实际来源。若用模拟可信通道，须单独标明这一假设。
- 用独立实验封装及合成测试向量验证认证成功、拒绝和撤销，使用标准密码库。绑定域、方向、角色、节点、密钥代次、会话、序号、启动号、路径版本和完整业务内容。定义密钥隔离与 nonce 唯一性，无法保证唯一性时拒绝发送。业务帧不能自动登记会话或恢复撤销权限。
- 接收顺序为有界解析、认证与权限、方向及可信路径、登记会话和共享窗口、事务归属与业务条件。认证失败、撤销和旧路径不得改变可信状态。区分传输层拒绝与通过准入后的业务拒绝。不能因新协议失败自动回落到未认证 v1。
- v1 已用满 128 字节，CRC 只检错。保留原格式和固定向量。DESIGN-01 的 74 字节公共开销、20 字节命令内容及 4 项采样只是预算算例。尚未确定正式协议版本、密钥管理、网关签发权限或设备单包能力。超出试验预算要显式报告，不截断、不把主机原型称为设备协议。

### 最小回归矩阵

| 输入 | 通过条件 |
| --- | --- |
| 两事务正序、逆序、重复回执，两个节点同编号 | 仅所属事务确认一次，其他事务独立推进 |
| 重复登记、满额、注销、未知编号、迟到与终态 | 无覆盖、无隐式建单、无悬空访问、无终态回退 |
| A 切 B、回切 A、重启，旧路径先送高序号再送合法低序号 | 旧授权全部失效，合法帧仍能交付 |
| 错轮次、内容冲突、未来执行时刻、超时前后、到期同刻 | 不误确认，保留原编号和有效期 |
| 错域、错密钥、标签或绑定字段改变、撤销、旧会话、发送端复用 nonce 加密新帧 | 失败不污染可信状态；用随后合法输入验证窗口和账本未受影响 |
| 旧 v1 向量、Python 参考、CORE-05 长时重放 | 兼容范围内保持一致。新行为有独立向量与明确的首差异解释 |

## 6. 验证与交付边界

将新测试接入 [CMake/CTest](../CMakeLists.txt)。除专项测试外运行完整回归。下列差异命令仅适用于仍以 232110d 为起点的情况；若基线已更新，替换为实际起点。

```sh
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure --no-tests=error
python3 -m unittest discover -s tests -v
git status -sb
git diff --check
git diff --cached --check
git diff --check 232110d HEAD
```

- 对注册、销毁和并发归属用例补跑 ASan/UBSan。已知 [CI 工作流](../.github/workflows/core.yml) 仅在 main 推送或以 main 为目标的 PR 触发。前序 PR 仍开放时，面向 main 的累计差异须另附实际基线到新 head 的增量比较链接。核实本次 head 对应的 cpp 和 model 结果，不复用 #20 的绿灯。此前 checkout 有 Node.js 20 弃用提示。
- 更新 README、阶段报告和交接。中文汇报提交、独立 PR、CI 链接、反例修复、测试结果、保留假设与未解决项。发现重复执行、旧路径占窗、错误确认、无界积压或未解释差异，保留最小输入，先定位再推进相关模块。
- 仅使用本公开仓库、虚构标识及公开合成数据。禁止引入私有源码、历史、文档、设备信息、网络配置或生产凭据。不得合并、关闭历史 PR、发布、接入设备、无线发射、编写实板固件或部署。
- 后续建议按独立阶段评审时钟与存储、采样兼容、资源与混合负载、硬件准入。本交接不授权自动跨入这些阶段。
