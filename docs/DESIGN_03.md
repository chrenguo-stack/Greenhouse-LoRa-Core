# DESIGN-03 · 可信时间与可重开账本

2026-12-13 · [总体计划 V1.0](N3L_MASTER_PLAN.md) · [A3/A4](N3L_ACCEPTANCE.md) · [DESIGN-01](DESIGN_01.md) · [DESIGN-02](DESIGN_02.md)

## 先验合同

仅 Linux 单写者主机实验。固定域、控制方、节点和容量。可信调用者负责首次安装、时间源、会话授权及独立保存校验锚。已有目录不允许重新初始化。重开必须读到同一格式、作用域、容量、摘要及完整状态，先提交递增启动号再返回。缺失、损坏、单侧回滚、并发打开、写失败一律停止，不能按空账本继续。SHA-256 用于检错，假设锚未同时回滚，不能防御两者一起被替换。

- A3 使用独立可信纪元估计 t、误差 e，要求 t−e ≥ issued、t+e < expires。先检查下溢、上溢、未同步和回退。持久记住中心、下界和已观察上界，三者均不得下降，即使扩大或缩小误差导致保守拒绝。已见过期不得重新生效。跨启动禁止把 Router 的本地 Tick 自动当作可信时刻。重试不修改原时限。
- 命令、帧序号各从 0 开始，会话从 1 开始，分别按 32 位最大值预留连续区间。先持久提交区间上界再返回，未用尾部跨启动丢弃。启动号和路径版本按 64 位受检递增，启动号耗尽停止，路径版本只随新启动重新开始。轮次 1～65535，沿用现有重试限制。任何计数耗尽均拒绝回绕。
- A4 每个命令准备时原子保存完整内容、pending 和接受编号高水位。准备提交后才能调用动作，结果独立提交后才能确认。重试只允许完全相同命令。未决只查不重做，完成返回原时刻。未决保留，完成记录仅在可信下界达到失效时回收，永不释放高水位。满表拒绝新键。命令分配与执行高水位分离。
- 存储接口仅供可信主机调用，认证接入仍走 Dispatcher。模拟动作按瞬时事件处理。对准备前、准备后动作前、动作后、结果提交前、结果提交后分别退出进程，另测丢确认、异常、写限额、损坏、回滚与重开。准备前允许首次执行，中间三处返回 unknown，提交后只读缓存。每键动作次数至多 1，非法输入动作数及编号复用均为 0。
- 以同目录临时文件、同步和原子替换提交有界快照与独立摘要。两次替换之间退出可能需要人工恢复，状态不符时隔离。仅证明进程故障模型，不推断掉电原子性、磨损、可信时钟精度或设备可用性。

## 结果与复核

[94e312f](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/94e312f) 先提交合同与测试，基线构建缺少 recovery.hpp。[bc7a5a8](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/bc7a5a8405c06de49ae8fde624414a3372a2769a) 加入[公共接口](../include/greenhouse_lora/recovery.hpp)、[存储实现](../src/recovery.cpp)和[认证接入](../src/dispatch.cpp)。[固定测试](../tests/cpp/recovery.cpp)使用域 3、控制方 4、节点 n、容量 2、命令 0、内容 sample、有效期 [5,20)。以下为开发自检，独立评审状态见 [PR #24](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/24)。Q1～Q5 待签认，功能断言不使用分位数。

| 组 | 输入和观察窗口 | 实际结果 |
| --- | --- | --- |
| A3 clock | 未同步、上下溢、5±1、6±1、18±1、19±1、重启回退、32 位时间末端 | 6±1、18±1 可执行，19±1 触及失效边界拒绝，重开后不能回退或换时限复用编号 |
| A3 counters | 三类区间跨启动弃尾，最大值前后与过量申请，启动和路径共用的 64 位后继函数，实际发送 65,535 轮 | 预留成功后才返回首值。耗尽拒绝，轮次结束为 unknown，原截止未改变。启动号实测 1→2，路径重启后从 1 重新分配，64 位上限由公共算术函数验证 |
| A4 interruptions | 第 6 步 fork 子进程内按五个检查点直接退出，另一次完成后丢确认。父进程第 8 步重新打开，9 步送同号异文 | 六条轨迹累计动作次数依次为 1、0、1、1、1、1。重开后依次 execute、unknown、unknown、unknown、cached、cached。两次缓存均返回 6。冲突全部拒绝 |
| A4 storage | 缺文件、重复安装、锁冲突、错域、旧快照、截断、满表、0 和 12 字节写配额、动作异常 | 拒绝不可信恢复，写失败后隔离。结果提交失败重开为 unknown，未决跨过期仍能查询，未观察到重复动作 |
| A3/A4 authenticated | 两次启动各自预留会话和序号，使用合成密钥及认证请求，先送坏标签和错误时间，再送合法副本 | 坏标签未推进时间，第一次执行，第二次读原结果。缺少可信时间不执行。存储隔离后封装停用 |

五组失败 0。原 CTest 24 组全部通过，合计 29/29。Python 177/177。ASan/UBSan 覆盖新五组及原分发三组，8/8。Linux x86-64、G++ 14.2、C++17、CMake 4.5.1、OpenSSL 3.5.7、Python 3.12.14。复现命令如下。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD=17
cmake --build build --parallel 2
ctest --test-dir build -R '^recovery[.]' -V --no-tests=error
ctest --test-dir build --output-on-failure --no-tests=error
python3 -m unittest discover -s tests -v
cmake -S . -B build-san -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD=17 \
  -DCMAKE_CXX_FLAGS='-Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie' \
  -DCMAKE_EXE_LINKER_FLAGS=-no-pie
cmake --build build-san --target recovery_tests dispatch_tests --parallel 2
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 \
  ctest --test-dir build-san -R '^(recovery[.]|design[.](ownership|authentication|paths)$)' --output-on-failure --no-tests=error
```

## 使用限制

- N3L-R1 使用 8 字节大端整数，记录复用 v1 编解码表示原命令及可选执行时刻，最多 4096 项。目录由可信调用方独占。state 与 anchor 是同目录不同文件。替换中断会拒绝不匹配的组合。摘要无密钥，两个文件一起回滚或恶意重算超出覆盖范围。生产需要独立可信锚。
- 时间推进、准备、完成分别重写快照；写放大、同步延迟与介质寿命待测。写配额只模拟写失败。进程退出无法验证真实掉电或存储控制器行为。未决长期占用容量，需外部复核，禁止盲目回收。
- Dispatcher 显式传入 Recovery 才启用持久执行；默认保留原内存对照。可信调用方需按预留区间给发送端分配编号，重启重新授权会话和路径。不会自动恢复在途发送事务、密钥、撤销清单或旧窗口。业务准入后才检查时间，时钟拒绝后重发须用新序号及原命令。真实时钟同步、动作持续时间与产品恢复流程另验。
