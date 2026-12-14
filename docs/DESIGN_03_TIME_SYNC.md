# DESIGN-03 · 无 RTC 远端控制节点认证授时（TS1 · Antigravity 分支）

2026-12-14 · [Q-V1.2](N3L_Q_V1_2.md) · [A3/A4 恢复](DESIGN_03.md) · [R02 双端撤销](DESIGN_02_REVOCATION.md)

## 先验合同

- 适用无纽扣电池独立 RTC、无 Wi-Fi SNTP 的远端控制/混合节点。节点冷启动或断电重启后本地时钟默认未同步，`NodeClock::now(local_mono_s)` 返回空。将其接入 `Dispatcher::receive(..., clock.now(...))` 时，收到任何控制命令必须返回 `clock` 拒绝且动作数为 0。
- 实验授时帧 `TS1` 固定前缀 ASCII `TS` + 版本 `0x01`，大端依次编码：域（4B）、控制方（4B）、代次（4B）、控制请求会话（4B）、节点启动号（8B）、路径版本（8B）、授时单调序号 `sync_seq`（4B）、T1 可信纪元秒 `unix_time`（8B）、初始误差上界 `error_bound`（2B）、节点名长度（1B）与名称、网关名长度（1B）与名称，尾附 `HMAC-SHA256(root, "N3L-TS1" || header_body)[:16]`。不含节点/网关名时固定 67 字节，短名 `n00` + `A` 共 71 字节，远小于 128/240 字节档位。
- 网关不持有控制根密钥 `root`，无法伪造或篡改时间。节点接收授时帧须严格按序核验：① 长度与版本；② `router.now()` 有效且 `router.admit(trusted_source, router.state()) == Admission::allow`；③ 域、控制方、代次、会话、节点名、启动号、路径版本与网关名全部精确匹配；④ `CRYPTO_memcmp` 校验 16 字节标签；⑤ `sync_seq` 严格大于本会话上次已接收序号（拒绝重放与旧序）；⑥ 初始 `error_bound <= max_initial_error_s` 且 `unix_time >= error_bound`，且新授时上界不得早于当前有效锚点下界（拒绝时间回拨）；⑦ 本地单调秒 `local_mono_s` 不得倒退。
- 授时成功后，`NodeClock::now(local_mono_s)` 按 `elapsed = local_mono_s - anchor_mono_s` 线性推进估值并向上取整累加晶振漂移 `ceil(elapsed * drift_ppm / 1,000,000)`（默认 40 MHz 晶振保守 `drift_ppm = 50`）。超过 `max_age_s`（默认 6 小时 = 21,600 秒）未收到新授时时自动过期返回空，停止新控制动作直至重新授时。
- 必须覆盖独立正反用例：冷启动无授时拒控、上线授时后正常执行且原命令跨重放不重做、固定 HMAC 向量与逐字节篡改/截短、错密钥/错域/错节点/错网关/旧路径/旧启动号、旧 `sync_seq` 重放、时间回拨、超过 6 小时过期停控后再授时恢复、以及模拟断电重启后新 `NodeClock` 初始拒控、重授时恢复新命令且持久化 `R1` 仍拦住旧编号重复执行。
