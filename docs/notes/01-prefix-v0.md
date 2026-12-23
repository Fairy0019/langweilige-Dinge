# 板块一 v0 复习笔记：从地址树到离散事件模拟

对应代码：`modules/01-prefix/`。这一版没有图形界面，目标是把“地址前缀树 + 概率流量 + 网络转发”的核心逻辑跑通，并用测试固定下来。

## 1. 地址就是一棵二叉树

IPv4 地址是 32 位整数，CIDR 前缀 `a.b.c.d/len` 表示“前 `len` 位固定，后 `32 - len` 位任意”。

- 掩码：`mask(len) = len == 0 ? 0 : 0xFFFFFFFF << (32 - len)`（注意 `len == 32` 时不能移位 32 位，C++ 中移位位数不能超过位宽）。
- 地址块大小：`2^(32 - len)`。
- 包含关系：`outer` 包含 `inner` 当且仅当 `inner.len >= outer.len` 且 `inner.network & mask(outer.len) == outer.network`。

把每一位看作“左/右”，所有前缀就构成一棵满二叉树：根是 `/0`，深度 `d` 的节点是长度为 `d` 的前缀。`10.0.0.0/8` 是深度 8 的节点，`10.1.0.0/16` 是它的后代。

## 2. 前缀树与最长前缀匹配（LPM）

`PrefixTrie<T>`（`include/prefix/prefix_trie.hpp`）就是这棵二叉树：

- 每个节点有 `child[2]` 和可选的 `value`。
- `insert(prefix, value)`：从根开始按前缀的位往下走，走 `len` 步，在终点写入值。
- `longest_match(ip)`：按 IP 的 32 位一路往下走，记录沿途**最深**的带值节点；走不下去就停。
- 复杂度：插入/查询都是 `O(32)`，与路由表项数无关——这正是路由器用前缀树而不是线性表的原因。
- `erase` 只清值不回收节点；`clear` 重置节点池。生产级实现会做路径压缩（Patricia/radix tree）和节点回收。

**对拍**：`tests/test_trie.cpp` 随机生成 300 个前缀，用 `vector` 暴力扫所有前缀找最长匹配，与树查询对比 3000 个随机 IP；再删掉一半前缀重复对比。这是复习数据结构时很值得养成的习惯：先写一个慢但显然正确的 oracle。

## 3. 离散事件模拟：堆 + 环形缓冲区

模拟器不按固定时间步长推进，而是维护一个事件最小堆（`BinaryHeap<Event, EventLater>`，`include/prefix/binary_heap.hpp`）：

- 事件按 `(time_ms, seq)` 排序，`seq` 保证同一时刻的事件顺序确定、可复现。
- 事件类型：`Arrival`（新包到达源主机）、`TxComplete`（链路发送完一帧，发送器空闲）、`Propagate`（帧经过传播时延到达下一节点）。
- 每条链路每个方向有一个固定容量的环形缓冲区（`RingBuffer<int>`，`include/prefix/ring_buffer.hpp`）作为 FIFO 队列；队列满则丢包。

**一个容易写错的点**：传播时延不占用发送器。最初我把 `latency + tx` 一起算进 `TxComplete`，结果链路吞吐被错误地限制为 `1 / (latency + tx)`，1 ms 时延的 100 Mbps 链路只能跑约 926 pps。正确做法是把“发送完成”和“到达下一跳”拆成两个事件：发送器在 `tx` 后空闲并开始发下一帧，帧在 `tx + latency` 后到达下一跳。这个 bug 是被单元测试和 trace 抓出来的，也顺便复习了**存储转发**和**流水线**。

## 4. 概率流量模型

`TrafficGenerator`（`src/traffic.cpp`）用 `std::mt19937_64` 固定种子驱动：

- **泊松到达**：到达间隔服从指数分布，`std::exponential_distribution<double>(lambda)`，`lambda` 是到达率（包/秒），均值为 `1/lambda`。泊松过程的无记忆性意味着“下一包什么时候来”与过去无关。
- **源/目的选择**：`std::discrete_distribution`，按权重抽样。
- **包大小**：`std::uniform_int_distribution<int>(min, max)`。

统计量（`src/stats.cpp`）：

- 送达率 = 送达数 / 发送数。
- 时延均值、总体标准差、最小值、最大值。
- 分位数用 nearest-rank：把时延排序，取第 `ceil(p/100 * n)` 个（从 1 开始计数）。
- 平均跳数 = 所有送达包经过的链路数之和 / 送达数。

**可复现性**：相同场景 + 相同种子 + 相同包数，结果逐位一致；测试 `simulator_is_deterministic_for_same_seed` 固定了这一点。

## 5. 网络转发规则（v0）

- 主机：如果目的就是自己，送达；否则把包发往唯一相邻的路由器（默认网关）。
- 路由器：TTL 先减 1，减到 0 就丢弃（`ttl_expired`）；然后对目的 IP 做最长前缀匹配，查不到就丢（`no_route`）；下一跳与自己相同也按无路由处理；下一跳存在但两者之间没有链路则丢（`no_link`）；链路队列满则丢（`queue_full`）。
- 链路：FIFO 队列 + 单发送器；串行化时延 `tx_ms = size_bytes * 8 / (bandwidth_mbps * 1000)`（因为 `bits / (Mbps * 1e6) * 1000 = bits / (Mbps * 1000)`）。
- 初始 TTL = 64。

v0 的简化：路由表项直接指向下一跳节点，直连主机用 `/32` 路由；没有 ARP、接口 IP、动态路由和拥塞控制。

## 6. 自测题

1. 为什么 `mask_for_length(32)` 要单独处理？直接写 `0xFFFFFFFFu << (32 - 32)` 有问题吗？（提示：移位 32 位是未定义行为。）
2. `10.0.0.0/8` 和 `10.1.0.0/16` 谁包含谁？`prefix_contains` 的两个判断条件分别防的是什么？
3. 前缀树查询为什么是 `O(32)` 而不是 `O(路由表项数)`？如果要支持 IPv6，树深变成多少？
4. 一条 10 Mbps 链路发送 1500 字节的帧，串行化时延是多少毫秒？如果传播时延是 5 ms，发送器什么时候能开始发下一帧？
5. 泊松到达率 1400 pps，平均包长 782 字节，10 Mbps 瓶颈链路的利用率大约是多少？队列长度为什么会有波动？
6. 分位数用 nearest-rank 时，`p95` 和 `p99` 在样本很少时分别取到哪个元素？
7. 如果把 `--seed` 换掉，哪些统计量会变？哪些不会？为什么？

## 7. 下一步（v1）

- 关卡与 VLSM 规划：把“切地址树”做成可交互的玩法。
- 地址浪费率、规则复杂度评分。
- 图形界面（raylib/SDL）或先做终端交互。
