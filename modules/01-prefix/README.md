# 任务 01：《前缀 / Prefix》

> 网络规划解谜 + 概率流量模拟 + 运营评分 + 局域网联机挑战。当前状态：**v4 已完成（含 TLS、认证、房间列表、回合计时器）**。
>
> 这是三个独立任务中的任务 01；任务区分与边界见仓库根 [`TASKS.md`](../../TASKS.md)，里程碑见 [`ROADMAP.md`](ROADMAP.md)。
>
> **第一次启动、不知道敲什么？看 [`docs/TUTORIAL.md`](docs/TUTORIAL.md)**：从构建到单机 `guide` 导览、再到联机对战的逐步引导。`prefix_plan` 和 `prefix_client` 启动后也都会直接提示下一步该做什么。

**语言 / Language**：所有程序默认跟随系统界面语言（中文系统自动中文，其他自动英文），也可以显式切换：启动参数 `--lang zh` / `--lang en`、环境变量 `PREFIX_LANG=zh|en`（优先级：`--lang` > `PREFIX_LANG` > 系统语言）。进入 `prefix_plan` 的 `prefix>` 或 `prefix_client` 的 `arena>` 交互提示符后，直接输入 `language` 回车即可随时在中英文间切换（`language en` / `language zh` 直接指定）。下面的示例输出为英文模式（`--lang en`）。

**定位**：写一个网络管理员的小游戏/模拟器。

- **v1**：VLSM 子网规划解谜——给定地址块和子网主机需求，在二叉前缀树上切分地址空间，按地址浪费和路由聚合评分。
- **v2**：把规划接入运营——自动生成主机、链路、路由表和流量，跑概率流量模拟，综合评分；新增 Zipf / 均匀目的分布、flow 抽样、两状态 MMPP 突发流量、置信区间、卡方检验和概率实验 CLI。
- **v3**：进阶协议机制——ACL 防火墙、NAT 目的地址转换、动态路由 RIP/OSPF、DNS 域名树、CDN LRU 缓存与 Zipf 命中率实验、VLAN/STP（并查集 + 生成树）、IPv6 128 位前缀树。
- **v4**：局域网联机——Winsock2 TCP、4 字节大端长度前缀协议与 `FrameDecoder`、文本字段序列化、权威房间/排行榜服务端 `prefix_server`、客户端 `prefix_client`、心跳/超时/断线重连/回放日志；打磨轮加入 **SChannel TLS 1.2 + 证书 pinning**、**PBKDF2 密码认证**、**多房间列表/创建/加入/离开**、**回合计时器自动结算**。
- **v0**：无头模拟核心——前缀树最长前缀匹配、FIFO 队列、串行化/传播时延、丢包分类与时延统计。

**不包含**：Roguelike 随机地图/掉落（任务 02）、双人地址树对战（任务 03）。

v3 与 v4 均已落地；任务 02/03 仍处于规划中。

## 独立构建与运行

在仓库根目录执行：

```powershell
# 构建 + 跑测试（107 个）
powershell -ExecutionPolicy Bypass -File modules\01-prefix\build.ps1

# 构建 + 跑测试 + 自动求解 vlsm-101 规划关卡
powershell -ExecutionPolicy Bypass -File modules\01-prefix\build.ps1 -Plan

# 构建 + 跑测试 + 运行流量模拟演示
powershell -ExecutionPolicy Bypass -File modules\01-prefix\build.ps1 -Run
```

脚本等价于在 `modules/01-prefix/` 下独立配置 CMake（也可以用 `cmake -S modules\01-prefix -B modules\01-prefix\build` 手动构建）。构建产物：

- `modules/01-prefix/build/Release/prefix_plan.exe` — v1 规划 + v2 运营 + v3 动态路由终端游戏
- `modules/01-prefix/build/Release/prefix_sim.exe` — v0/v2/v3 场景模拟器（含 ACL、NAT）
- `modules/01-prefix/build/Release/prefix_lab.exe` — 概率、DNS、CDN、IPv6、STP/VLAN 实验工具
- `modules/01-prefix/build/Release/prefix_server.exe` — v4 权威房间/排行榜服务端
- `modules/01-prefix/build/Release/prefix_client.exe` — v4 终端客户端（交互 / `--auto`）
- `modules/01-prefix/build/Release/prefix_tests.exe` — 107 个单元测试

## v4：局域网联机（权威房间/排行榜 + TLS/认证/房间/计时器）

- 协议：`[4 字节大端长度][payload]`，payload 为 `TYPE\nkey=value\n...`，值转义 `\\`、`\n`、`\r`；`FrameDecoder` 处理 TCP 粘包/拆包
- 流程：`HELLO/WELCOME`（发会话令牌）→ `START/ROUND`（广播同一关卡文本）→ `SUBMIT`（每子网一个字段）→ 服务端权威 `score_plan` → `SCORED` → 全部在线玩家提交后 `ROUND_END`（排行榜/胜者）→ `REPLAY` 重放；`HEARTBEAT/HEARTBEAT_ACK` 与令牌重连
- 代码：`net_protocol.*`、`tcp_socket.*`、`arena_server.*`、`server_main.cpp`、`client_main.cpp`

```powershell
# 终端 1：启动服务端（默认 vlsm-101，也可 --level 指定关卡文件）
modules\01-prefix\build\Release\prefix_server.exe --port 5555

# 终端 2 / 3：交互客户端
modules\01-prefix\build\Release\prefix_client.exe --port 5555 --name alice
modules\01-prefix\build\Release\prefix_client.exe --port 5555 --name bob

# 自动模式：连接 -> START（若需要）-> 本地求解 -> SUBMIT -> 打印 SCORED / ROUND_END
modules\01-prefix\build\Release\prefix_client.exe --port 5555 --name alice --auto
```

交互客户端命令：`start | auto | submit <subnet>=<cidr> ... | heartbeat | replay | rooms | create <name> | join <id> | leave | quit`。自动客户端输出示例：

```text
Connected to 127.0.0.1:5555 as alice
[server] WELCOME id=1 name=alice phase=waiting players=1 room=1 room_name=lobby round=0 token=...
[server] ROUND level=<194 chars> level_name=vlsm-101 round=1 timeout_ms=60000
[server] SCORED errors= round=1 score=100 stars=3 valid=1
[server] ROUND_END leaderboard=alice:100:3 reason=all_submitted round=1 winner=alice
```

### TLS（Windows SChannel）

- `prefix_server --tls --cert <server.pfx> --cert-password <pw>` 用 SChannel 包装每条连接（TLS 1.2）
- 客户端 `--tls --cacert <server.crt>` 对服务器证书做 DER pinning；`--insecure` 仅用于演示
- 测试证书在 `certs/`（自签、CN=localhost、SAN localhost + 127.0.0.1，PFX 口令 `prefix-dev`，仅测试用）

```powershell
modules\01-prefix\build\Release\prefix_server.exe --port 5555 --tls --cert modules\01-prefix\certs\server.pfx --cert-password prefix-dev
modules\01-prefix\build\Release\prefix_client.exe --port 5555 --name alice --tls --cacert modules\01-prefix\certs\server.crt
```

### 认证（PBKDF2-HMAC-SHA256）

- `prefix_lab users add users.txt <name> <password> [iterations]` 生成用户文件（随机盐 + PBKDF2-HMAC-SHA256）
- 服务端 `--users users.txt` 开启密码认证；`HELLO` 需带正确的 `password` 或重连 `token`，失败返回 `ERROR auth_failed`
- 客户端 `--password <pw>`；明文模式下密码可被窃听，请配合 `--tls`

```powershell
modules\01-prefix\build\Release\prefix_lab.exe users add users.txt alice wonderland 10000
modules\01-prefix\build\Release\prefix_server.exe --port 5555 --users users.txt --tls --cert modules\01-prefix\certs\server.pfx --cert-password prefix-dev
modules\01-prefix\build\Release\prefix_client.exe --port 5555 --name alice --password wonderland --tls --cacert modules\01-prefix\certs\server.crt
```

### 房间列表与回合计时器

- 默认房间 `1: lobby`；`ROOMS` / `CREATE_ROOM` / `JOIN_ROOM` / `LEAVE_ROOM`，每房间独立回合、独立排行榜，`--max-room-players` 控制容量（默认 16）
- 客户端交互命令：`rooms`、`create <name>`、`join <id>`、`leave`；自动模式支持 `--room <id>`
- `--round-timeout <ms>`（默认 60000，0 关闭）：到期未提交的在线玩家记 `SCORED valid=0 errors=round timeout`，广播 `ROUND_END reason=timeout`

测试：`test_net_protocol.cpp`、`test_arena_server.cpp`、`test_crypto_auth.cpp`、`test_tls.cpp`、`test_arena_polish.cpp`（含真实 SChannel TLS 回环与认证/房间/计时器整合）；原理与自测题见 [`docs/notes/01-prefix-v4.md`](docs/notes/01-prefix-v4.md)。

## v3：ACL、NAT、动态路由、DNS、CDN、VLAN/STP、IPv6

### ACL 防火墙（`prefix_sim`）

场景文件新增 `acl <router> <permit|deny> <destination_prefix>`：按配置顺序匹配目的前缀，第一条匹配生效，默认 permit；在路由器 TTL 减 1 之后、路由查找之前执行，被拒包计入 `acl_denied`。

```powershell
modules\01-prefix\build\Release\prefix_sim.exe modules\01-prefix\scenarios\acl-demo.net --packets 2000 --seed 42
```

`scenarios/acl-demo.net` 在 `r2` 上先拒绝 `10.0.2.30/32`（h3）、再允许 `10.0.2.0/24`，2000 包约一半送达、一半 `acl_denied`：

```text
Delivered  : 1004 / 2000 (50.20%)
Dropped    : 996 (no_route=0, ttl_expired=0, queue_full=0, no_link=0, acl_denied=996)
```

### 动态路由 RIP / OSPF（`prefix_plan`）

运营关卡新增 `routing ospf`（默认，按时延的链路状态 Dijkstra，等距比跳数再比节点编号）或 `routing rip`（按跳数的距离向量同步 Bellman-Ford，最大 15 跳，16 视为不可达）。

`levels/triangle-routing.net`：`r1--1ms--r2--1ms--r3` 加直连 `r1--10ms--r3`。RIP 选 1 跳直连（平均时延约 12 ms），OSPF 选 2 ms 的两跳路径（平均时延约 4 ms）。

```powershell
modules\01-prefix\build\Release\prefix_plan.exe modules\01-prefix\levels\triangle-routing.net --auto
```

输出会标注 `routing=rip` / `routing=ospf`。

### DNS 域名树（`DomainTree<T>` + `prefix_lab dns`）

按标签从右到左存储（`com -> example -> www`）；大小写不敏感，允许一个结尾点；支持精确查找和通配符 `*.example.com`（`resolve` 先精确、再从最具体父域向外逐级尝试通配符）。

```powershell
modules\01-prefix\build\Release\prefix_lab.exe dns
```

### CDN LRU 缓存（`LruCache` + `prefix_lab cdn`）

`LruCache<Key, Value>` 用 `std::unordered_map` + 自写双向链表实现 O(1) 的 `get`/`put`，统计命中、未命中、淘汰次数与命中率。

```powershell
# 100 个对象、Zipf 指数 1.0、5 万次请求、缓存 10 个对象
modules\01-prefix\build\Release\prefix_lab.exe cdn 10 100 50000 1.0 42
```

输出 LRU 命中率，并与“静态最优（缓存最热的前 capacity 个对象）”命中率对比。

### NAT 目的地址转换（`prefix_sim`）

场景新增 `nat <router> <public_ip> <inside_host>`：到达 NAT 路由器且目的为 `public_ip` 的包被重写到内网主机，再查路由表；统计输出 `NAT : translations=...`。ACL 在 NAT 之前执行（匹配公网目的 IP）。

```powershell
modules\01-prefix\build\Release\prefix_sim.exe modules\01-prefix\scenarios\nat-demo.net --packets 500 --seed 42
```

### VLAN / STP 与 IPv6（`prefix_lab`）

- `DisjointSet` 并查集 + Kruskal 生成树：STP 转发/阻断链路，支持 trunk/VLAN access 的 VLAN 可达性
- `Ipv6Trie<T>`：128 位 IPv6 地址解析/RFC 5952 规范化 + 最长前缀匹配

```powershell
modules\01-prefix\build\Release\prefix_lab.exe stp
modules\01-prefix\build\Release\prefix_lab.exe ipv6
```

原理与自测题见 [`docs/notes/01-prefix-v3.md`](docs/notes/01-prefix-v3.md)。

## v2：运营模式与概率评估

### 运营关卡 `levels/branch-office.net`

它在 `vlsm-101` 的基础上增加 operations 段：两台路由器、路由器间 10 Mbps 瓶颈链路、六个子网接入、三条 flow 和 20 ms 的 p95 目标。

```powershell
# 自动求解 + 运营模拟 + 综合评分
modules\01-prefix\build\Release\prefix_plan.exe modules\01-prefix\levels\branch-office.net --auto

# 交互模式；命令新增 run（单独重跑运营模拟），submit 会自动跑运营模拟
modules\01-prefix\build\Release\prefix_plan.exe modules\01-prefix\levels\branch-office.net

# 覆盖关卡默认发包参数（仅 operations 模拟）
modules\01-prefix\build\Release\prefix_plan.exe modules\01-prefix\levels\branch-office.net --auto --packets 5000 --seed 7 --rate 1000
```

`--auto` 运营部分输出：

```text
== Operations ==
Network    : 2 routers, 6 hosts, 12 routes, routing=ospf
Packets    : 1000 (seed=42, rate=1200.0 pps)
Delivered  : 1000 / 1000 (100.00%)
Dropped    : 0 (no_route=0, ttl_expired=0, queue_full=0, no_link=0, acl_denied=0)
Latency ms : min=7.062 avg=8.219 stddev=0.828 p50=8.073 p95=9.856 p99=10.951 max=12.320
Hops       : avg=3.000
NAT        : translations=0
Latency CI : 95% CI for mean = [8.167, 8.270] ms (n=1000)
Delivery CI: 95% Wilson CI = [99.617%, 100.000%]
Target p95 : 20.0 ms
Ops score  : 100.0/100 (delivery rate * latency factor)
Plan score : 100/100 (3/3 planning stars)
Total      : 100.0/100  *** (3/3 stars)
```

运营评分规则：

```text
operations_score = 100 * delivery_rate * min(1, target_p95 / p95)
total_score      = 0.4 * planning_score + 0.6 * operations_score
3 星：规划 3 星且总分 >= 90
2 星：规划至少 2 星且总分 >= 70
1 星：其余合法方案
```

operations 配置（写在关卡文件里，`subnet`/`router` 必须先声明）：

```text
router r1
router r2
routerlink r1 r2 10 5 16          # 路由器间链路：带宽 Mbps、时延 ms、队列容量
attach hq r1 100 1 32             # 子网 <-> 路由器访问链路
flow hq branch-b 3                # 源子网 -> 目的子网，权重
rate 1200                         # 泊松到达率；或 arrivals mmpp ...
size 64 1500
target_p95 20
packets 1000
seed 42
```

`build_operations_scenario` 会为每个子网生成一个代表主机（IP 取分配前缀内第一个可用地址），按路由器图上的 Dijkstra 最短时延路径自动生成每台路由器的路由表（下一跳为第一跳路由器，本地子网直接指向主机），再用 flow 作为流量矩阵交给模拟器。

### 概率流量模型（`prefix_sim` 与场景文件）

新增场景命令：

```text
arrivals poisson                         # 默认，速率来自 rate 行
arrivals mmpp <low> <high> <q_lh> <q_hl> <low|high>   # 两状态连续时间 MMPP
dest_model weighted                      # 默认，用 dest 的显式权重
dest_model uniform                       # 目的等概率
dest_model zipf <exponent>               # 按 dest 声明顺序做 Zipf 排名
flow <src_host> <dst_host> <weight>      # 显式 flow 矩阵；存在时忽略 source/dest 权重
```

- **Zipf**：权重 `1 / rank^exponent`，`rank` 从 1 开始。
- **MMPP**：状态按速率 `q_low_to_high` / `q_high_to_low` 切换，平稳高状态占比 `q_lh / (q_lh + q_hl)`，长期平均速率 `pi_low*low + pi_high*high`；`--rate` 覆盖只适用于泊松到达。
- **统计输出**：`Latency CI`（均值 95% 正态近似区间）和 `Delivery CI`（95% Wilson 区间）。

Zipf + MMPP 演示场景 `scenarios/zipf-burst.net`：

```powershell
modules\01-prefix\build\Release\prefix_sim.exe modules\01-prefix\scenarios\zipf-burst.net --packets 3000 --seed 42
```

```text
Delivered  : 2326 / 3000 (77.53%)
Dropped    : 674 (no_route=0, ttl_expired=0, queue_full=674, no_link=0, acl_denied=0)
Latency ms : min=7.063 avg=12.396 stddev=4.673 p50=9.798 p95=19.455 p99=20.262 max=20.919
Latency CI : 95% CI for mean = [12.206, 12.586] ms (n=2326)
Delivery CI: 95% Wilson CI = [76.005%, 78.991%]
```

### 概率实验工具 `prefix_lab`

```powershell
# MMPP：解析平均速率 vs 模拟平均速率
modules\01-prefix\build\Release\prefix_lab.exe mmpp 100 1000 2 8 200000 99

# 卡方均匀性检验
modules\01-prefix\build\Release\prefix_lab.exe chi-square 10 10000 42

# Zipf：理论权重 vs 经验频率
modules\01-prefix\build\Release\prefix_lab.exe zipf 1.0 4 100000 7
```

原理与自测题见 [`docs/notes/01-prefix-v2.md`](docs/notes/01-prefix-v2.md)。

## v1：VLSM 规划终端游戏 `prefix_plan`

纯规划关卡（默认内置 `vlsm-101` 或 `levels/vlsm-101.net`）：

```powershell
modules\01-prefix\build\Release\prefix_plan.exe          # 交互模式
modules\01-prefix\build\Release\prefix_plan.exe --auto   # 自动求解并打分
```

交互命令（启动后输入 `guide` 可进入分步导览）：

```text
guide                 interactive step-by-step walkthrough
list                  show level and current allocations
alloc <subnet> <cidr> allocate a prefix, e.g. alloc hq 192.168.0.0/24
unalloc <subnet>      remove an allocation
auto                  let the VLSM solver fill an optimal plan
tree                  draw allocated prefixes as a binary prefix tree
run                   run the operations simulation (if configured)
submit                validate, score and run operations if configured
reset                 clear all allocations
help / quit
```

`vlsm-101` 自动求解结果：

```text
#   Subnet          Need  Allocated            Usable  Addrs  Waste  Status
1   hq               200  192.168.0.0/24          254    256     56  ok
2   branch-a         100  192.168.1.0/25          126    128     28  ok
3   branch-b         100  192.168.1.128/25        126    128     28  ok
4   dmz               25  192.168.2.0/27           30     32      7  ok
5   guest             10  192.168.2.32/28          14     16      6  ok
6   wan-link           2  192.168.2.48/31           2      2      0  ok

Valid      : yes
Required   : 437 hosts
Allocated  : 562 addresses (optimal 562)
Extra waste: 0 addresses; total waste rate 22.2%
Routes     : 4 after aggregation (optimal 4)
Score      : 100/100  *** (3/3 stars)
```

规则：

- 可用主机数：`/0../30` 为 `2^(32-len) - 2`，`/31` 为 2（RFC 3021），`/32` 为 1。
- VLSM 求解：按块大小从大到小、从基地址块起点顺序打包（首次适应递减）。
- 校验：子网缺失/重复/未知、前缀越界、容量不足、前缀重叠。
- 路由聚合：兄弟前缀逐层合并，统计聚合后的路由条数。
- 规划分：`70 * min(1, 最优分配/你的分配) + 30 * min(1, 最优路由数/你的聚合路由数)`；3 星要求零额外浪费且路由数不高于最优。

原理与自测题见 [`docs/notes/01-prefix-v1.md`](docs/notes/01-prefix-v1.md)。

## v0：无头网络模拟器 `prefix_sim`

```powershell
modules\01-prefix\build\Release\prefix_sim.exe --show
modules\01-prefix\build\Release\prefix_sim.exe modules\01-prefix\scenarios\demo-office.net --packets 5000 --seed 7 --rate 1500
modules\01-prefix\build\Release\prefix_sim.exe --help
```

演示输出（`--packets 2000 --seed 42`）：

```text
Scenario   : demo-office
Packets    : 2000 (seed=42, rate=1400.0 pps)
Delivered  : 1990 / 2000 (99.50%)
Dropped    : 10 (no_route=0, ttl_expired=0, queue_full=10, no_link=0, acl_denied=0)
Latency ms : min=7.071 avg=10.358 stddev=2.757 p50=9.347 p95=16.213 p99=17.693 max=19.350
Hops       : avg=3.000
NAT        : translations=0
Latency CI : 95% CI for mean = [10.237, 10.479] ms (n=1990)
Delivery CI: 95% Wilson CI = [99.082%, 99.728%]
Simulated  : 1444.40 ms
```

场景文件格式（`scenarios/demo-office.net`）：

```text
# 以 # 开头的是注释
name demo-office
host h1 10.0.1.10
router r1
link h1 r1 100 1 32          # 带宽 Mbps、传播时延 ms、队列容量（包）
route r1 10.0.2.0/24 r2      # 前缀 -> 下一跳节点
rate 1400                    # 泊松到达率（包/秒）
source h1 3                  # 源主机及权重
dest h3 1                    # 目的主机及权重
size 64 1500                 # 包大小均匀分布（字节）
```

v0 的抽象：主机把非本机流量发往唯一相邻的路由器（默认网关）；路由器路由表项直接指向下一跳**节点**，直连主机用 `/32` 路由表示。

原理与自测题见 [`docs/notes/01-prefix-v0.md`](docs/notes/01-prefix-v0.md)。

## 本任务目录结构

```text
modules/01-prefix/
├── CMakeLists.txt          # 可作为顶层工程独立配置
├── build.ps1               # 本任务独立构建脚本（-Run / -Plan）
├── README.md               # 本文件
├── ROADMAP.md              # 任务 01 里程碑
├── docs/notes/
│   ├── 01-prefix-v0.md     # 地址树、事件模拟、泊松流量
│   ├── 01-prefix-v1.md     # VLSM、路由聚合、评分
│   ├── 01-prefix-v2.md     # 运营模式、Zipf/MMPP、置信区间、卡方
│   ├── 01-prefix-v3.md     # ACL、NAT、RIP/OSPF、DNS、CDN LRU、VLAN/STP、IPv6
│   └── 01-prefix-v4.md     # TCP 长度前缀协议、权威服务端、TLS/认证、房间列表、回合计时器
├── certs/                  # 仅测试用的自签证书（PEM/PFX），见 certs/README.md
├── include/prefix/         # 头文件（ip, ipv6, trie, heap, ring buffer, topology, routing, routing_protocols, vlan_stp, traffic, stats, scenario, simulator, level, vlsm, operations, domain_tree, lru_cache, crypto, auth, net_protocol, tcp_socket, transport, tls_socket, arena_server）
├── src/                    # 核心库 + prefix_sim / prefix_plan / prefix_lab / prefix_server / prefix_client 入口
├── tests/                  # 107 个单元测试 + 轻量断言框架
├── levels/
│   ├── vlsm-101.net        # 纯规划关卡
│   ├── branch-office.net   # 规划 + 运营关卡
│   └── triangle-routing.net # RIP vs OSPF 对比关卡
└── scenarios/
    ├── demo-office.net     # 泊松 + 加权目的
    ├── zipf-burst.net      # MMPP + Zipf 目的
    ├── acl-demo.net        # ACL 防火墙演示
    └── nat-demo.net        # NAT 目的地址转换演示
```
