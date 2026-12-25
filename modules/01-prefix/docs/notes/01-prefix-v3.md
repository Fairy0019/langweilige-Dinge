# 板块一 v3 复习笔记：ACL、动态路由、DNS 域名树、CDN 缓存

v3 从路线图的“进阶协议机制”里选了四项落地：

1. **ACL 防火墙**（接入 `prefix_sim` 模拟器）
2. **动态路由 RIP / OSPF**（接入 `prefix_plan` 运营模式）
3. **DNS 域名树**（`DomainTree<T>` + `prefix_lab dns`）
4. **CDN LRU 缓存与命中率**（`LruCache` + `prefix_lab cdn`）

NAT、VLAN/STP、IPv6 前缀树留到后续。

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

## 5. 新增测试与运行

测试总数从 52 增加到 **71**：

- `test_acl.cpp`：ACL 解析、匹配、顺序、默认 permit、在正确路由器生效；
- `test_routing_protocols.cpp`：OSPF/RIP 选路差异、OSPF 等时延 tie-break、RIP 链式收敛与 15 跳上限、不可达、非法输入；
- `test_domain_tree.cpp`：精确查找、通配符、多级通配符、更新/删除/清空、非法域名；
- `test_lru_cache.cpp`：淘汰顺序、更新、命中/未命中统计、容量 0、删除与清空；
- `test_operations.cpp` 增补：`routing rip` 解析、三角拓扑下一跳差异、报告中的 `routing=`；
- `test_scenario.cpp` 增补：ACL 解析与错误。

```powershell
# 构建 + 测试
powershell -ExecutionPolicy Bypass -File modules\01-prefix\build.ps1

# ACL 演示
modules\01-prefix\build\Release\prefix_sim.exe modules\01-prefix\scenarios\acl-demo.net --packets 2000 --seed 42

# RIP vs OSPF 演示
modules\01-prefix\build\Release\prefix_plan.exe modules\01-prefix\levels\triangle-routing.net --auto

# DNS 域名树 / CDN LRU 缓存演示
modules\01-prefix\build\Release\prefix_lab.exe dns
modules\01-prefix\build\Release\prefix_lab.exe cdn 10 100 50000 1.0 42
```

## 6. 自测题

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

## 7. 下一步

- 补齐 v3 剩余项：NAT、VLAN/STP（并查集 + 生成树）、IPv6 128 位前缀树；或把 RIP/OSPF 做成真正的报文交互过程。
- v4 联机：TCP 粘包/拆包、长度前缀协议、权威服务端、断线重连。
