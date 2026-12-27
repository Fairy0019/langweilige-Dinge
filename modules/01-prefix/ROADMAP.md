# 任务 01 路线图：《前缀 / Prefix》

**一句话**：在二叉前缀树上切分地址空间（VLSM），按概率流量模型运营网络（ACL、NAT、RIP/OSPF 动态路由），用 DNS 域名树、IPv6 前缀树、VLAN/STP 和 CDN LRU 缓存等机制扩展，最后通过 TCP 权威服务端进行房间挑战/排行榜联机。

> 本路线图只属于任务 01。其他任务见仓库根 [`TASKS.md`](../../TASKS.md)。

## 里程碑

- [x] **v0 无头模拟核心 + CLI + 测试**
  - [x] IPv4 / CIDR 解析、掩码、包含关系
  - [x] 自实现二叉前缀树（插入、删除、最长前缀匹配、精确匹配）
  - [x] 自实现二叉堆（离散事件队列）与环形缓冲区（链路 FIFO 队列）
  - [x] 拓扑、链路、路由表、场景文件解析
  - [x] 泊松到达 + 加权源/目的 + 均匀包大小（固定种子可复现）
  - [x] 逐跳转发：TTL、串行化时延、传播时延、队列满/无路由/无链路丢包
  - [x] 统计：送达率、丢包分类、时延均值/标准差/分位数、平均跳数
  - [x] 初始 19 个单元测试（含前缀树对拍暴力、堆对拍 `std::priority_queue`）
- [x] **v1 关卡与规划（终端版）**
  - [x] 关卡数据结构：地址块、子网主机需求（`levels/vlsm-101.net`）
  - [x] VLSM 子网划分求解/校验（首次适应递减 + 贪心打包）
  - [x] 路由聚合（兄弟前缀合并）与聚合后路由条数统计
  - [x] 地址浪费率、额外浪费、综合评分（0–100 + 三星）
  - [x] 二叉前缀树 ASCII 可视化（压缩链 + 聚合路由标注）
  - [x] 终端交互界面 `prefix_plan`（`list/alloc/unalloc/auto/tree/submit/reset`）
  - [ ] 图形界面（raylib/SDL），放到 v2 之后按需做
- [x] **v2 概率与评估 + 规划接入运营**
  - [x] 把 v1 的地址分配接入 v0 模拟器：分配地址 -> 自动生成主机/链路 -> Dijkstra 生成路由表 -> 跑流量 -> 综合评分（`operations.*`、`levels/branch-office.net`）
  - [x] 更多流量模型：Zipf / 均匀 / 加权目的分布、显式 flow 矩阵、两状态连续时间 MMPP 突发流量
  - [x] 解析值与模拟值对比：MMPP 平稳平均速率 vs 模拟平均速率（`prefix_lab mmpp`）
  - [x] 统计评估：正态分位数、均值置信区间、Wilson 比例区间、卡方拟合优度检验（`stats.*`、`prefix_lab`）
  - [x] 卡方检验 RNG 均匀性（`prefix_lab chi-square`，单元测试）
  - [x] 种子关卡：`packets`/`seed` 可写在关卡文件并用 CLI 覆盖，运行可复现
  - [ ] 关卡列表菜单、Monte Carlo 自动调平衡（留到后续）
- [x] **v3 进阶协议机制**
  - [x] ACL 防火墙（场景 `acl` 规则、首匹配生效、默认 permit、`acl_denied` 丢包统计、`scenarios/acl-demo.net`）
  - [x] NAT（静态目的地址转换：`nat <router> <public_ip> <inside_host>`、哈希转换表、`nat_translations` 统计、`scenarios/nat-demo.net`）
  - [x] DNS 域名树（`DomainTree<T>`、大小写/结尾点归一化、精确 + 通配符解析、`prefix_lab dns`）
  - [x] VLAN / STP（`DisjointSet` 并查集 + Kruskal 生成树阻断环路 + VLAN 可达性、`prefix_lab stp`）
  - [x] 动态路由：RIP（跳数，同步 Bellman-Ford，最大 15 跳）/ OSPF（时延，Dijkstra），接入运营关卡 `routing ospf|rip`
  - [x] IPv6（128 位地址解析/规范化、`Ipv6Trie<T>` 最长前缀匹配、`prefix_lab ipv6`）
  - [x] CDN 缓存（LRU：哈希表 + 双向链表）与 Zipf 命中率实验（`LruCache`、`prefix_lab cdn`）
- [x] **v4 联机（局域网权威房间/排行榜）**
  - [x] 真 socket 编程：Winsock2 TCP、4 字节大端长度前缀协议、文本字段转义序列化、`FrameDecoder` 处理粘包/拆包
  - [x] 权威服务端 `prefix_server`：HELLO/WELCOME 会话令牌、START/ROUND/SUBMIT/SCORED/ROUND_END、服务端校验并计分、排行榜、心跳超时、断线重连
  - [x] 客户端 `prefix_client`：交互命令 `start/auto/submit/heartbeat/replay/quit` 与 `--auto` 自动求解提交
  - [x] 回合同步、重放日志（`REPLAY` 消息 / `replay_text()`）
- [x] **v4 打磨：TLS、认证、房间列表、回合计时器**
  - [x] Windows SChannel TLS 1.2（`TlsServerContext`/`TlsClientContext`/`TlsTransport`、PFX 证书、客户端 DER 证书 pinning、`--tls/--cert/--cacert/--insecure`）
  - [x] 认证：纯 C++ SHA-256/HMAC/PBKDF2-HMAC-SHA256、用户文件 `prefix_lab users add/list`、`--users/--password`、`auth_failed`、登录令牌与连接接管
  - [x] 房间列表：`ROOMS/ROOM_LIST`、`CREATE_ROOM`、`JOIN_ROOM`、`LEAVE_ROOM`，每房间独立回合/排行榜/容量限制
  - [x] 回合计时器：`--round-timeout`、`ROUND timeout_ms`、超时自动 `SCORED(round timeout)` + `ROUND_END reason=timeout`
  - [x] 中文/English 切换：`--lang zh|en`、`PREFIX_LANG`、默认跟随系统语言；`prefix_plan`/`prefix_client` 交互导览与所有任务 01 CLI 输出中文化

当前测试数：107 个（v0 19 + v1 14 + v2 19 + v3 32 + v4 基础 8 + v4 打磨 12 + i18n 3）。

## 三科映射

| 学科 | 落点 |
|---|---|
| 数据结构 | 二叉前缀树 / Patricia 树（IPv4 + 128 位 IPv6）、二叉堆、环形缓冲区、图、字典树（DNS 域名树）、哈希表 + 双向链表（LRU）、并查集（STP）、哈希转换表（NAT）、布隆过滤器（可选） |
| 概率论 | 泊松过程、指数分布、MMPP、离散加权分布、Zipf、均匀分布、期望/方差/分位数、大数定律、中心极限定理、置信区间、Wilson 区间、卡方检验、马尔可夫链、排队论 |
| 计算机网络 | IPv4/CIDR/VLSM、IPv6、ARP/MAC、路由表与 LPM、RIP（距离向量）/ OSPF（链路状态）、ACL 防火墙、NAT、VLAN/STP、TTL/ICMP、TCP/UDP、DNS 域名树与通配符、CDN 缓存命中率、TCP 长度前缀帧/粘包拆包、权威服务端、心跳与重连、回合同步与重放 |

## 本任务工程约定

- C++20，CMake，核心库不依赖第三方库；测试用自带的轻量断言框架。
- 逻辑与渲染/输入分离；核心模拟必须能无头运行和单测。
- 随机性统一用固定种子，保证可复现；测试里对拍 STL 或暴力实现。
- 笔记放 `docs/notes/`，每个里程碑至少留一篇笔记或一组实验数据。
- 任务自包含：代码、测试、关卡、场景、文档都在 `modules/01-prefix/` 下，不依赖其他任务。
