# DESIGN-03 · 无 RTC 远端控制节点认证授时（TS1 · Antigravity 分支）

2026-12-14 · [Q-V1.2](N3L_Q_V1_2.md) · [A3/A4 恢复](DESIGN_03.md) · [R02 双端撤销](DESIGN_02_REVOCATION.md)

## 先验合同

- 适用无纽扣电池独立 RTC、无 Wi-Fi SNTP 的远端控制/混合节点。节点冷启动或断电重启后本地时钟默认未同步，`NodeClock::now(local_mono_s)` 返回空。将其接入 `Dispatcher::receive(..., clock.now(...))` 时，收到任何控制命令必须返回 `clock` 拒绝且动作数为 0。
- 实验授时帧 `TS1` 固定前缀 ASCII `TS` + 版本 `0x01`，大端依次编码：域（4B）、控制方（4B）、代次（4B）、控制请求会话（4B）、节点启动号（8B）、路径版本（8B）、授时单调序号 `sync_seq`（4B）、T1 可信纪元秒 `unix_time`（8B）、初始误差上界 `error_bound`（2B）、节点名长度（1B）与名称、网关名长度（1B）与名称，尾附 `HMAC-SHA256(root, "N3L-TS1" || header_body)[:16]`。不含节点/网关名时固定 67 字节，短名 `n00` + `A` 共 71 字节，远小于 128/240 字节档位。
- 网关不持有控制根密钥 `root`，无法伪造或篡改时间。节点接收授时帧先以 `CRYPTO_memcmp` 完成 16 字节标签认证，再严格按序核验：① 长度与版本；② 域、控制方、代次、会话与节点名精确匹配；③ `router.now()` 有效、`router.admit(trusted_source, router.state()) == Admission::allow`，且启动号、路径版本与活动网关名一致；④ `sync_seq` 非零且严格大于本会话上次已接收序号（拒绝重放与旧序）；⑤ 初始 `error_bound <= max_initial_error_s` 且 `unix_time >= error_bound`，新授时上界不得早于当前有效锚点下界（拒绝时间回拨）；⑥ 本地单调秒 `local_mono_s` 不得倒退且启动号不得漂移。
- 授时成功后，`NodeClock::now(local_mono_s)` 按 `elapsed = local_mono_s - anchor_mono_s` 线性推进估值并向上取整累加晶振漂移 `ceil(elapsed * drift_ppm / 1,000,000)`（默认 40 MHz 晶振保守 `drift_ppm = 50`）。超过 `max_age_s`（默认 6 小时 = 21,600 秒）未收到新授时时自动过期返回空，停止新控制动作直至重新授时。
- 必须覆盖独立正反用例：冷启动无授时拒控、上线授时后正常执行且原命令跨重放不重做、固定 HMAC 向量与逐字节篡改/截短、错密钥/错域/错节点/错网关/旧路径/旧启动号、旧 `sync_seq` 重放、时间回拨、超过 6 小时过期停控后再授时恢复、以及模拟断电重启后新 `NodeClock` 初始拒控、重授时恢复新命令且持久化 `R1` 仍拦住旧编号重复执行。

## 实现与固定向量

- 合同与失败测试提交 `be3c7c0` 在旧库上因缺少 `greenhouse_lora/time_sync.hpp` 按预期编译失败。
- 最小实现提交 `3d5b9e9` 新增 [time_sync.hpp](../include/greenhouse_lora/time_sync.hpp) 与 [time_sync.cpp](../src/time_sync.cpp)，对外提供 `issue_time_sync` 与 `NodeClock`（默认 `drift_ppm = 50`、`max_age_s = 21600`、`max_initial_error_s = 5`），不改动既有 `Dispatcher`、`Recovery` 或 `v1` 帧格式。
- 固定向量（`domain=3, controller=4, generation=5, session=1, boot=1, path_version=1, sync_seq=1, unix_time=1000, error_bound=1, node="n00", gateway="A"`，测试全零/递增 `root` 见 [time_sync.cpp](../tests/cpp/time_sync.cpp)）：总长 **71 字节**，由 Python 标准库 `hmac.new(root, b"N3L-TS1" + body, hashlib.sha256).digest()[:16]` 独立预计算标签为 `edbcb6c22d640e5e1f355eab32937db2`，与 C++ 主机端逐字节一致。

## 复核与证据（Antigravity 工程自检）

- 环境：Linux x86-64、G++ 13.3.0、C++17 Debug、OpenSSL 3.0.13、Python 3.12.16。构建均在仓库外独立目录执行。
- **ASan/UBSan 专项与邻近回归**：`-fsanitize=address,undefined -fno-omit-frame-pointer` 覆盖 `core.*`、`exit.integration`、`recovery.*`、`design.gateway`、`design.revocation`、`design.time_sync`、`design.ownership`、`design.authentication`、`design.paths` 共 **15/15 通过**（无内存越界、UAF 或未定义行为）。
- **全量回归**：标准 Debug 构建全量 CTest **54/54 通过**，`python3 -m unittest discover -s tests -v` **177/177 通过**。

```sh
ctest --test-dir build -R '^(design[.]time_sync|design[.]revocation|recovery[.].*)$' -V --no-tests=error
python3 -m unittest discover -s tests -v
```

## 剩余限制

- 本阶段仅验证主机 C++17 协议合同、认证与失同步停控状态机，未测试 T1 主机真实 NTP 校时源、网关串口分发调度、ESP32-C6 实际 40 MHz 晶振温漂或真实掉电。
- 生产侧 `sync_seq` 持久化单调推进、T1 定期重授时节拍（建议市电控制/混合节点上线即授时，随后每 1～2 小时重授时，6 小时自动失效）以及与真实控制流共用空口时的排队成本，留待 [Q-V1.2 主机对照](N3L_Q_V1_2.md) 与 M5 实板逐项核实。未授权合入 main、进入 M5、实板或发布。
