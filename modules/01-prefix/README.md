# 任务 01：《前缀 / Prefix》

> 网络规划解谜 + 流量模拟（单机）。当前状态：**v1 已完成，可玩**。
>
> 这是三个独立任务中的任务 01；任务区分与边界见仓库根 [`TASKS.md`](../../TASKS.md)，里程碑见 [`ROADMAP.md`](ROADMAP.md)。

**定位**：写一个网络管理员的小游戏/模拟器。v1 是 VLSM 子网规划解谜：给定地址块和子网主机需求，在二叉前缀树上切分地址空间，按地址浪费和路由聚合评分。v0 是概率流量模拟核心：排列前缀树转发、FIFO 队列、时延和丢包统计。

**不包含**：Roguelike 随机地图/掉落（任务 02）、双人地址树对战（任务 03）。

## 独立构建与运行

在仓库根目录执行：

```powershell
# 构建 + 跑测试
powershell -ExecutionPolicy Bypass -File modules\01-prefix\build.ps1

# 构建 + 跑测试 + 自动求解 VLSM 关卡
powershell -ExecutionPolicy Bypass -File modules\01-prefix\build.ps1 -Plan

# 构建 + 跑测试 + 运行流量模拟演示
powershell -ExecutionPolicy Bypass -File modules\01-prefix\build.ps1 -Run
```

脚本等价于在 `modules/01-prefix/` 下独立配置 CMake（也可以用 `cmake -S modules\01-prefix -B modules\01-prefix\build` 手动构建）。构建产物：

- `modules/01-prefix/build/Release/prefix_plan.exe`
- `modules/01-prefix/build/Release/prefix_sim.exe`
- `modules/01-prefix/build/Release/prefix_tests.exe`

## v1：VLSM 规划终端游戏 `prefix_plan`

```powershell
# 交互模式（默认使用内置 vlsm-101 关卡）
modules\01-prefix\build\Release\prefix_plan.exe

# 读取关卡文件并直接看自动求解结果
modules\01-prefix\build\Release\prefix_plan.exe modules\01-prefix\levels\vlsm-101.net --auto
```

交互命令：

```text
list                  show level and current allocations
alloc <subnet> <cidr> allocate a prefix, e.g. alloc hq 192.168.0.0/24
unalloc <subnet>      remove an allocation
auto                  let the VLSM solver fill an optimal plan
tree                  draw allocated prefixes as a binary prefix tree
submit                validate and score the current plan
reset                 clear all allocations
help / quit
```

`--auto` 输出示例：

```text
#   Subnet          Need  Allocated            Usable  Addrs  Waste  Status
1   hq               200  192.168.0.0/24          254    256     56  ok
2   branch-a         100  192.168.1.0/25          126    128     28  ok
3   branch-b         100  192.168.1.128/25        126    128     28  ok
4   dmz               25  192.168.2.0/27           30     32      7  ok
5   guest             10  192.168.2.32/28          14     16      6  ok
6   wan-link           2  192.168.2.48/31           2      2      0  ok

192.168.0.0/22
|-- 192.168.0.0/23  [aggregated route]
|   |-- 192.168.0.0/24  hq
|   `-- 192.168.1.0/24
|       |-- 192.168.1.0/25  branch-a
|       `-- 192.168.1.128/25  branch-b
`-- 192.168.2.0/26
    |-- 192.168.2.0/27  dmz
    `-- 192.168.2.32/27
        |-- 192.168.2.32/28  guest
        `-- 192.168.2.48/31  wan-link

Valid      : yes
Required   : 437 hosts
Allocated  : 562 addresses (optimal 562)
Extra waste: 0 addresses; total waste rate 22.2%
Routes     : 4 after aggregation (optimal 4)
Score      : 100/100  *** (3/3 stars)
```

关卡文件格式（`levels/vlsm-101.net`）：

```text
name vlsm-101
base 192.168.0.0/22       # 可分配的地址块
subnet hq 200             # 子网名 + 需要的主机数
subnet branch-a 100
```

规则与评分：

- 可用主机数：`/0../30` 为 `2^(32-len) - 2`，`/31` 为 2（RFC 3021 点对点），`/32` 为 1。
- 校验：子网缺失/重复/未知、前缀越界、容量不足、前缀重叠。
- 路由聚合：兄弟前缀逐层合并，统计聚合后的路由条数。
- 综合分：`70 * min(1, 最优分配/你的分配) + 30 * min(1, 最优路由数/你的聚合路由数)`。
- 3 星：零额外浪费且路由数不高于最优；2 星：额外浪费不超过最优分配的 25%；否则 1 星。

原理与自测题见 [`docs/notes/01-prefix-v1.md`](docs/notes/01-prefix-v1.md)。

## v0：无头网络模拟器 `prefix_sim`

读取场景文件（或内置 `demo-office`），按泊松过程发包，逐跳模拟路由器的**最长前缀匹配**、链路**串行化 + 传播时延**、FIFO 队列与丢包，输出送达率、丢包原因、时延分位数等统计。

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
Dropped    : 10 (no_route=0, ttl_expired=0, queue_full=10, no_link=0)
Latency ms : min=7.071 avg=10.358 stddev=2.757 p50=9.347 p95=16.213 p99=17.693 max=19.350
Hops       : avg=3.000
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
│   └── 01-prefix-v1.md     # VLSM、路由聚合、评分
├── include/prefix/         # 头文件（ip, trie, heap, ring buffer, topology, ...）
├── src/                    # 核心库 + prefix_sim / prefix_plan 入口
├── tests/                  # 33 个单元测试 + 轻量断言框架
├── levels/vlsm-101.net     # v1 关卡
└── scenarios/demo-office.net  # v0 场景
```
