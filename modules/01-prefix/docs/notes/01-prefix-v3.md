# 板块一 v3 复习笔记：ACL、NAT、动态路由、DNS、VLAN/STP、IPv6、CDN 缓存

v3 的“进阶协议机制”分两轮全部落地：

1. **ACL 防火墙**（接入 `prefix_sim` 模拟器）
2. **动态路由 RIP / OSPF**（接入 `prefix_plan` 运营模式）
3. **DNS 域名树**（`DomainTree<T>` + `prefix_lab dns`）
4. **CDN LRU 缓存与命中率**（`LruCache` + `prefix_lab cdn`）
5. **NAT 目的地址转换**（接入 `prefix_sim` 模拟器）
6. **VLAN / STP**（`DisjointSet` 并查集 + Kruskal 生成树 + VLAN 可达性）
7. **IPv6 128 位前缀树**（地址解析/规范化 + `Ipv6Trie<T>`）

其中 ACL、RIP/OSPF、DNS、CDN 是前半部分，NAT、VLAN/STP、IPv6 是补齐部分（见第 5–7 节）。

## 1. ACL 防火墙

场景文件新增：

```text
acl <router> <permit|deny> <destination_prefix>
```

语义：

- 规则只配置在路由器上，按**配置顺序**匹配目的 IP 前缀，**第一条匹配的规则生效**；
- 没有任何规则匹配时默认 `permit`；
- 路由器转发时在 TTL 减 1 之后、路由查找之前执行 ACL；
- 被拒绝的包计入新的丢包原因 `acl_denied`。

例子 `scenarios/acl-demo.net`：

```text
acl r2 deny 10.0.2.30/32
acl r2 permit 10.0.2.0/24
```

`r2` 拒绝去往 h3 的包，但允许同一网段里的 h4；目的为 h4 的包照常送达。2000 包的结果是约 50% 送达、约 50% `acl_denied`。

测试覆盖：规则顺序、permit 优先于后续 deny、默认 permit、规则只在配置它的路由器生效，以及解析错误。

## 2. 动态路由：OSPF（链路状态）vs RIP（距离向量）

运营关卡新增一行：

```text
routing ospf     # 默认：按总时延选路
routing rip      # 按跳数选路，最大 15 跳
```

`routing_protocols.*` 把“路由器图 → 每对路由器的下一跳矩阵”独立出来，`next[s][t]` 表示从 `s` 去 `t` 的第一跳路由器（`next[s][s] = s`，不可达为 -1）。

### 2.1 OSPF 风格：Dijkstra

- 边权是链路时延 `latency_ms`；
- 对每个源路由器跑一次 Dijkstra（复用自实现的 `BinaryHeap`）；
- 距离相同时先比跳数，再比节点编号；
- 记录 `first_hop[t]`：从源到 `t` 的最短路径上的第一跳；
- 全源复杂度约 `O(R * (E log R))`（R 路由器数，E 路由器链路数）。

### 2.2 RIP 风格：同步 Bellman-Ford

- 距离度量是跳数，直连邻居距离 1；
- 每轮用上一轮的距离表做松弛：

```text
d_new[s][t] = min over neighbours v of (1 + d_old[v][t])
next[s][t] = 使上式最小的邻居 v
```

- 同步更新（整轮用旧表），结果与路由器遍历顺序无关；
- 最多跑 R 轮，收敛后距离 > 15 的条目标为不可达（RIP 用 16 表示无穷大）；
- 等距时优先选择编号更小的下一跳，保证确定性。

### 2.3 两者什么时候选不同的路？

`levels/triangle-routing.net`：

```text
r1 --1ms-- r2 --1ms-- r3
 \________10ms________/
```

- OSPF：`r1 -> r2 -> r3` 总时延 2 ms，优于直连 10 ms，下一跳是 `r2`；
- RIP：直连 `r1 -> r3` 是 1 跳，`r1 -> r2 -> r3` 是 2 跳，下一跳是 `r3`。

在 `triangle-routing.net` 里 RIP 的端到端平均时延约 12 ms（10 ms 直连 + 两端接入链路），把 `routing rip` 改成 `routing ospf` 会降到约 4 ms。RIP 不考虑时延权重，只关心跳数。

补充：RIP 的经典问题是“坏消息传得慢”（count-to-infinity），本实现用 15 跳上限截断，不模拟逐轮传播的收敛过程。

## 3. DNS 域名树

`DomainTree<T>`（`include/prefix/domain_tree.hpp`）把域名按标签**从右到左**存进一棵树：

```text
com
└── example
    ├── @ (example.com)
    ├── www (www.example.com)
    ├── api (api.example.com)
    └── * ( *.example.com )
```

规则：

- 大小写不敏感，允许一个结尾点（`WWW.Example.COM.` 等价于 `www.example.com`）；
- 标签：字母/数字/`-`/`_`，长度 1–63，总长 ≤ 253；不允许空标签；
- 通配符 `*` 只能作为完整的最左标签出现（`*.example.com` 合法，`a.*.com` 非法）；
- `exact_lookup(name)` 只做精确查找；
- `resolve(name)` 先查精确记录；没有则从最具体的父域开始依次尝试 `*.<parent>`，直到根通配符 `*` 为止；
- `*.example.com` 可以匹配多级子域（如 `deep.blog.example.com`），因为 `*.blog.example.com` 不存在时会继续尝试 `*.example.com`。

每个节点用 `std::map<std::string, Node>` 存子标签，查找复杂度 `O(标签数 * log 分支数)`；如果改成哈希表可以降到期望线性，但会失去字典序输出。

`prefix_lab dns` 用一棵示例树演示精确匹配、通配符、大小写/结尾点和 NXDOMAIN。

## 4. CDN LRU 缓存

`LruCache<Key, Value>`（`include/prefix/lru_cache.hpp`）：

- **哈希表** `std::unordered_map<Key, Node*>` 负责 O(1) 定位节点；
- **自写双向链表** 维护最近使用顺序：头部最新、尾部最旧；
- `get(key)`：
  - 命中：命中计数 +1，把节点移到头部；
  - 未命中：未命中计数 +1，返回 `nullopt`；
- `put(key, value)`：
  - 已存在：更新值并移到头部；
  - 不存在：头插新节点；若 `size > capacity`，删除尾部节点（最久未使用），淘汰计数 +1；
- 容量为 0 时 `get` 永远未命中、`put` 不存储；
- `hit_rate = hits / (hits + misses)`。

操作都是 O(1)（哈希表期望 O(1)）。

### 4.1 用 Zipf 请求流看命中率

`prefix_lab cdn <capacity> <objects> <requests> <zipf_exponent> <seed>`：

- `objects` 个文件按 Zipf 权重 `1 / rank^s` 被请求；
- 请求依次进入 LRU 缓存；
- 输出 LRU 命中率，并和“静态最优”对比：如果提前知道热度、把缓存位固定留给最热的前 `capacity` 个对象，命中率上界是多少。

示例 `cdn 10 100 50000 1.0 42`：LRU 命中率 39.87%，静态最优 56.46%。LRU 不需要预先知道热度，靠访问历史自动把热对象留在缓存里；请求数足够多、分布平稳时它会逼近静态最优，但容量更小或分布更偏时差距会变化。这也是为什么 CDN 通常把最热内容放到离用户最近的边缘节点（LRU/ LFU 缓存）。

## 5. NAT：目的地址转换

场景文件新增：

```text
nat <router> <public_ip> <inside_host>
```

语义（静态 DNAT）：

- 包到达配置了 NAT 的路由器时，若目的 IP 等于 `public_ip`，把包的目的节点重写为 `inside_host`，并把目的 IP 换成内网主机 IP，再查路由表转发；
- NAT 路由器上维护一张 `std::unordered_map<Ipv4, int>` 转换表（公网 IP -> 内网主机节点），查找期望 O(1)；
- 每次命中翻译计入 `Stats::nat_translations`，`prefix_sim` 输出新增 `NAT : translations=...`；
- 同一个路由器上不允许重复映射同一个公网 IP。

顺序很重要：**TTL 递减 → ACL（匹配翻译前的目的 IP）→ NAT 重写 → 路由查找**。所以 ACL 规则应该写公网 IP；NAT 之后的私网地址不参与同一轮的 ACL 匹配。

`scenarios/nat-demo.net`：外部主机 `ext(203.0.113.10)` 发包给公网 VIP `pub(203.0.113.80)`，`r1` 上 `nat r1 203.0.113.80 web` 把它翻译到内网 `web(10.0.0.10)`，再经 `r2` 送达。500 包结果：送达 500、`NAT : translations=500`。去掉 `nat` 行则 `r1` 查不到公网地址路由，全部 `no_route`。

## 6. VLAN / STP：并查集 + 生成树

`include/prefix/vlan_stp.hpp`、`src/vlan_stp.cpp`：

- **`DisjointSet`（并查集）**：路径压缩 + 按秩合并，`find` 均摊接近 O(1)，`unite` 返回 false 表示已连通（会成环）；
- **`stp_cost(bandwidth_mbps)`**：简化 802.1D 代价表（≥10 Gbps→2，≥1 Gbps→4，≥100 Mbps→19，≥10 Mbps→100，其余 250）；也可在 `SwitchLink::cost` 里显式指定正数覆盖；
- **`compute_spanning_tree(links, switch_count)`**：把所有链路按 `(cost, 输入下标)` 排序，用并查集做 Kruskal：
  - 两端点不连通 → 加入 `forwarding`（STP 转发状态）；
  - 已连通 → 加入 `blocked`（冗余链路被 STP 阻断，避免二层环路）。
  - 图不连通时得到生成森林，`total_cost` 为转发链路代价和。
- **VLAN 可达性** `vlan_connected(..., vlan, from, to)`：只在 `forwarding` 链路里搜索，并且链路必须携带该 VLAN（`vlan == 0` 是 trunk 携带所有 VLAN，`vlan > 0` 只允许匹配的 access VLAN）。被 STP 阻断的链路即使 VLAN 匹配也不能用。

`prefix_lab stp` 的内置演示：4 台交换机 A/B/C/D，A-B（1 Gbps, trunk）、B-C（1 Gbps, VLAN 10）、C-D（100 Mbps, trunk）、A-D（100 Mbps, VLAN 10，冗余）、B-D（100 Mbps, trunk，冗余）。Kruskal 选中前三条（代价 4+4+19=27），A-D 和 B-D 被阻断。于是 VLAN 10 的 A↔C、A↔D 可达；VLAN 20 只能走 trunk（A-B、C-D），B-C 是 VLAN 10 access 链路，所以 A↔C、A↔D 不可达。这演示了“STP 负责无环，VLAN 负责隔离”。

## 7. IPv6 128 位前缀树

`include/prefix/ipv6.hpp`、`src/ipv6.cpp`、`include/prefix/ipv6_trie.hpp`：

- `Ipv6` 用 8 个 16 位 hextet 表示；
- `parse_ipv6`：支持 `::` 压缩（最多一次，且必须至少压缩掉一组 16 位），普通形式必须恰好 8 组；每组 1–4 个十六进制数字；不支持内嵌 IPv4；
- `format_ipv6`：按 RFC 5952——小写、去掉每组前导零、用 `::` 压缩最长的连续零组（长度 ≥ 2，并列取最靠前的一组）；
- `Ipv6Prefix` + `make_ipv6_prefix`：长度 0–128，主机位清零；
- `Ipv6Trie<T>`：和 IPv4 前缀树同构的二叉树，只是深度变成 128：
  - `bit_at(ip, i) = (hextets[i/16] >> (15 - i%16)) & 1`；
  - 插入/查询 O(128)，最长前缀匹配沿途记录最深的带值节点；
  - 支持插入覆盖、精确匹配、删除、清空；
  - 测试除了边界用例外，还拿 120 个随机前缀、800 个随机 128 位地址和暴力扫描做对拍。

`prefix_lab ipv6` 演示：`::/0` default route、`2001:db8::/32` ISP、`2001:db8:1::/48` branch A、`2001:db8:1:2::/64` LAN A2，分别查 `2001:db8:1:2::42`、`2001:db8:1:3::1`、`2001:db8:2::1`、`2001:db9::1`、`fe80::1`，验证最长前缀匹配。

## 8. 新增测试与运行

测试总数从 52 增加到 **84**（v3 全部）；随后 v4 联机测试再加 8 个，总计 92：

- `test_acl.cpp`：ACL 解析、匹配、顺序、默认 permit、在正确路由器生效；
- `test_routing_protocols.cpp`：OSPF/RIP 选路差异、OSPF 等时延 tie-break、RIP 链式收敛与 15 跳上限、不可达、非法输入；
- `test_domain_tree.cpp`：精确查找、通配符、多级通配符、更新/删除/清空、非法域名；
- `test_lru_cache.cpp`：淘汰顺序、更新、命中/未命中统计、容量 0、删除与清空；
- `test_nat.cpp`：NAT 规则解析/校验、公网 VIP 重写送达、无规则/ACL 拦截/配置在错误路由器时的行为；
- `test_ipv6.cpp`：解析/规范化、前缀归一化与包含、`Ipv6Trie` 基本 LPM、随机对拍、非法长度；
- `test_vlan_stp.cpp`：并查集、STP 代价表、Kruskal 选边与平局、生成森林、VLAN 可达性、非法输入；
- `test_operations.cpp` 增补：`routing rip` 解析、三角拓扑下一跳差异、报告中的 `routing=`；
- `test_scenario.cpp` 增补：ACL 解析与错误。

```powershell
# 构建 + 测试
powershell -ExecutionPolicy Bypass -File modules\01-prefix\build.ps1

# ACL / NAT 演示
modules\01-prefix\build\Release\prefix_sim.exe modules\01-prefix\scenarios\acl-demo.net --packets 2000 --seed 42
modules\01-prefix\build\Release\prefix_sim.exe modules\01-prefix\scenarios\nat-demo.net --packets 500 --seed 42

# RIP vs OSPF 演示
modules\01-prefix\build\Release\prefix_plan.exe modules\01-prefix\levels\triangle-routing.net --auto

# DNS 域名树 / CDN LRU 缓存 / IPv6 / STP 演示
modules\01-prefix\build\Release\prefix_lab.exe dns
modules\01-prefix\build\Release\prefix_lab.exe cdn 10 100 50000 1.0 42
modules\01-prefix\build\Release\prefix_lab.exe ipv6
modules\01-prefix\build\Release\prefix_lab.exe stp
```

## 9. 自测题

1. ACL 的第一条匹配和默认策略分别是什么？如果把 `permit 10.0.2.0/24` 写在 `deny 10.0.2.30/32` 前面，h3 的流量会怎样？
2. 场景里路由器在 TTL 减 1 之后、路由查找之前做 ACL，这个顺序会怎样影响被 ACL 丢弃的包？如果 ACL 放在路由查找之后呢？
3. OSPF 和 RIP 分别用什么度量？为什么三角拓扑里两者的下一跳不同？
4. RIP 为什么要限制最大 15 跳、16 表示不可达？同步 Bellman-Ford 最多需要多少轮收敛？
5. OSPF 的距离相同时，本实现怎样打破平局？这样做对可复现性有什么好处？
6. 域名树为什么反着存标签？`*.example.com` 和 `*.cdn.example.com` 同时存在时，`img.cdn.example.com` 会命中哪个？
7. `resolve("deep.blog.example.com")` 在只有 `*.example.com` 时为什么也能命中？这对应 DNS 通配符的什么行为？
8. LRU 缓存中，`get` 命中后为什么要移动节点？`put` 一个已存在的 key 需要淘汰吗？
9. 用哈希表 + 双向链表实现 LRU，为什么不用数组或单链表？各个操作的时间复杂度是多少？
10. Zipf 请求流下，LRU 命中率和静态最优命中率分别代表什么？如果请求分布随时间剧烈变化，哪一个更可能胜出？
11. 为什么 `prefix_lab cdn 10 100 50000 1.0 42` 的 LRU 命中率低于静态最优？LRU 需要什么条件才逼近静态最优？
12. NAT 场景里 ACL 写在 `nat` 之前匹配的是公网 IP 还是私网 IP？如果想把 ACL 放在 NAT 之后，需要改模拟器的哪一步？
13. NAT 转换表为什么可以用哈希表？如果需要 PAT（端口复用），键应该从“目的公网 IP”改成什么？返回流量怎么查表？
14. Kruskal 求 STP 时，为什么用并查集就能判断链路会不会成环？`cost` 和 `输入下标` 分别起什么作用？
15. VLAN 20 的流量为什么不能走 B-C 这条 VLAN 10 access 链路？trunk 链路和 access 链路在判断“是否携带某 VLAN”时有什么区别？
16. IPv6 的 `::` 为什么最多只能出现一次？解析 `2001:db8:0:0:1:0:0:1` 时规范化为什么得到 `2001:db8::1:0:0:1` 而不是把两个零段都压缩？
17. `Ipv6Trie` 的深度为什么是 128？如果随机生成 128 位地址时只比较前几组，可能会漏测哪些最长前缀匹配情况？

## 10. 下一步

- v3 机制已全部补齐；v4 联机（TCP 长度前缀协议、权威房间服务端、心跳/重连/重放）见 [`01-prefix-v4.md`](01-prefix-v4.md)。
- 可继续扩展：真正的 RIP/OSPF 报文交互过程、带端口 PAT、每 VLAN 独立 STP（PVST）、IPv6 场景化模拟。
