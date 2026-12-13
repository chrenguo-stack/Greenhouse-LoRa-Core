# DESIGN-02 · A1/A2 主机验收合同

2026-12-13 · 仅公开合成输入。[原反例](DESIGN_01.md)在 ced9e56 重放为 sequential_ack=0、by_id_ack=1。首差异位于共享窗口首次提交，旧逐项试配仅作诊断。

## 归属与生命周期

单线程事件循环，多个事务可同时在途。每个域、逻辑控制方、节点仅一个不可复制的实验 Dispatcher，合并模拟两端。按值持有事务、双向窗口和独立内存账本，容量正数，按命令号递增登记。重复、旧号、满额、非法分别拒绝，不逐出。显式注销销毁对象，未决先由调用方保留核查记录，编号高水位不回退。查询返回值副本。禁止用新号重做 unknown。路径、轮次、传输会话不改变命令键。

可信事件源提供唯一 Router 和真实上一跳。按长度与标记、认证及撤销、当前来源与路径、方向及登记会话、共享窗口、业务顺序处理。每帧至多提交一次。未知号不建单，业务拒绝保留窗口。核验完整原命令、当前发送路径及轮次、有效执行时刻和截止。先处理同刻全部回执再 poll，超时同刻可确认，过期同刻已发为 unknown。终态不重开。

## 独立实验封装

单控制方签发请求，节点签发回执。网关仅转发。seal 是可信端测试夹具能力，不给转发者。可信管理面预置 32 字节合成根密钥及代次、每方向会话与下一个安全序号。未知序号停发。每方向唯一发送实例，禁止并行克隆或丢失状态后重建同一密钥会话。严格递增，重传复用原密文。同代次撤销不可逆。进程恢复、凭据分发、撤销传播与上一跳密码证明未验证。

整数大端。上下文为 ASCII N3L-D2、域/控制方/代次各 4、角色兼方向 1（请求 1，回执 2）、节点长度 1 及名称、会话 4。HMAC-SHA256(root, 上下文) 作为 AES-256-GCM 子密钥。nonce 为零 4、会话 4、序号 4。明文为完整 v1。外层为 D2 两字节、序号 4、密文、标签 16。AAD 为上下文、外层前六字节、启动号及版本各 8、网关长度 1 和名称（1～32 字节）。隐含字段由接收端独立提供，认证后还要比对真实来源。试验上限 150，超过 128 显式报告，绝不截断或回落。未分配正式版本。

通过条件见[验收矩阵](N3L_ACCEPTANCE.md)。用正逆序、跨节点同号、容量、注销、超时与过期、无效高序号后合法低序号、路径切换回切及重启、密钥与字段篡改、撤销和 nonce 复用做断言。错误确认、未授权动作、旧路径占窗及悬空访问均须为零。

补充边界：执行时间不得早于本次登记后首次发送，重试允许携带首次执行时间。poll 直接返回已封装请求，避免调用方分两步重复分配序号。旧代次永久撤销，只有可信管理入口 rotate 能以同一身份、更高代次和双向更高会话换代，新会话重建窗口，账本与事务原样保留。该入口模拟已获独立授权的操作。

## 复核与证据

[先验测试 4c5cc24](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/4c5cc24) 在原库编译时缺少 dispatch.hpp。[实现 0dabf88](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/commit/0dabf88ef6d92a72dc443fdc976e5fccd5cd70a5) 通过以下确定性主机检查。复核角色为本阶段开发自检，外部评审见 [PR #23](https://github.com/chrenguo-stack/Greenhouse-LoRa-Core/pull/23)。Q1～Q5 未签认，本次按功能断言逐项判定，无分位指标。

| 验收 | [固定输入](../tests/cpp/dispatch.cpp)与观察 | 本地主机结果 |
| --- | --- | --- |
| A1 / R01 | design.ownership，节点 n、m，容量 2，第 5 步发送，7 步正逆序，10、11、12、20 步覆盖截止。检查满表、注销后迟到、同号跨节点、错轮次和异文 | 1 组通过。2 号回执先到时只确认 2，1 仍等待。无错误确认或终态回退，超时后及过期同刻按预期为 unknown |
| A2 / R02 | design.authentication，两条 Python AESGCM 独立固定向量，域 3、控制方 4、代次 5、全零测试根、n 经 A、启动和路径均为 1、双向会话 1/2、序号 9、命令 2。篡改外层、密文或标签，错域、身份、方向、密钥、会话、来源，撤销与换代 | 1 组通过。高序号无效输入后低序号可执行一次。换代重试读缓存。nonce 回退、复用、耗尽和未知起点均停发 |
| A1、A2 | design.paths，5～15 步，A→B→A 后启动号递增。旧路径高序号先到，再送有效低序号。已入窗序号 100 后切换，序号 0 仍过旧 | 1 组通过。旧授权占窗、重复动作均为 0，跨网关重试保留第 6 步结果 |
| 兼容 | 原 design.interfaces、v1 固定向量、Python 参考、CORE-05 差异与长时矩阵 | 全部 CTest 24/24，Python 177/177，失败 0。旧逐项试配仍可复现丢失，禁止在新入口外遍历 ack |

[实现入口](../include/greenhouse_lora/dispatch.hpp)和[实现细节](../src/dispatch.cpp)。传输拒绝为 format、revoked、auth、path 或 rejected（附窗口结果），业务结果为 unowned、mismatch、confirmed 或 Executor 的原决定。未知归属也已占用合法传输序号。轮询无包可通过 outcome 查状态，封装失败不发送。每方向最多保留 64 个位置，事务和账本各限 capacity，单个域内节点实例总数由可信调用方限定。不能把两端同进程测试工具直接暴露给网关。

Linux x86-64，G++ 14.2，CMake 4.5.1，OpenSSL 3.5.7，Python 3.12.14。新专项在 ASan/UBSan 下 3/3，无诊断。完整命令如下。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD=17
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure --no-tests=error
python3 -m unittest discover -s tests -v
cmake -S . -B build-san -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_STANDARD=17 \
  -DCMAKE_CXX_FLAGS='-Wall -Wextra -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie' \
  -DCMAKE_EXE_LINKER_FLAGS=-no-pie
cmake --build build-san --target dispatch_tests --parallel 2
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 \
  ctest --test-dir build-san -R '^design[.](ownership|authentication|paths)$' --output-on-failure --no-tests=error
```
