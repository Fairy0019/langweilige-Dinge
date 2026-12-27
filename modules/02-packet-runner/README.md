# 任务 02：《数据包 Roguelike / Packet Runner》

> 单人 Roguelike 冒险（终端原型）。当前状态：**v0 已完成，可玩**。
>
> 这是三个独立任务中的任务 02；任务区分见仓库根 [`TASKS.md`](../../TASKS.md)，里程碑见 [`ROADMAP.md`](ROADMAP.md)。

你扮演**一个数据包**，从源主机 `src` 出发，在随机生成的网络中逐跳前进，目标是到达目的主机 `dst`：不能随机丢包，也不能把 TTL 耗尽。

- **树/图**：每局按种子随机生成分层网络（源主机 → 路由器层 1..L → 目的主机，2–3 台路由器/层），每台路由器有一张自实现的**二叉前缀树路由表**（`/24` 目的前缀、`/8`、默认 `/0`）。
- **概率**：每条链路有独立的 `丢包概率` 与 `拥塞概率`；每跳基础消耗 1 点 TTL，拥塞额外 -1 TTL，丢包立即失败；固定种子完全可复现。
- **网络**：路由器显示自己的路由表，对目的 IP 做**最长前缀匹配（LPM）**得到推荐下一跳；你可以跟推荐走，也可以冒险选别的邻居（比如绕开高丢包链路）。

## 独立构建与运行

在仓库根目录执行：

```powershell
# 构建 + 跑测试（10 个）
powershell -ExecutionPolicy Bypass -File modules\02-packet-runner\build.ps1

# 构建 + 测试 + 蒙特卡洛演示
powershell -ExecutionPolicy Bypass -File modules\02-packet-runner\build.ps1 -Simulate
```

也可从仓库根构建全部任务（`scripts\build.ps1` 会同时跑任务 01 和任务 02 的测试）。构建产物：

- `modules/02-packet-runner/build/Release/packet_runner.exe` — 终端游戏 + `--simulate` 蒙特卡洛
- `modules/02-packet-runner/build/Release/packet_runner_tests.exe` — 10 个单元测试

也可以直接单独配置：`cmake -S modules\02-packet-runner -B modules\02-packet-runner\build`。

## 语言切换

所有输出都支持中文 / English：默认跟随系统界面语言（中文 Windows 自动中文，其他自动英文），也可以：

```powershell
# 启动参数（任意位置）
.\modules\02-packet-runner\build\Release\packet_runner.exe --lang zh
.\modules\02-packet-runner\build\Release\packet_runner.exe --lang en

# 环境变量
$env:PREFIX_LANG = "zh"

# 交互中直接切换（在 runner> 提示符下）
language        # 中英文互换
language en     # 切英文
language zh     # 切中文
```

## 快速开始

```powershell
# 交互模式（默认 seed=42, 4 层, 初始 TTL=12）
.\modules\02-packet-runner\build\Release\packet_runner.exe

# 指定种子/层数/初始 TTL
.\modules\02-packet-runner\build\Release\packet_runner.exe --seed 7 --layers 5 --ttl 15

# 非交互蒙特卡洛：让数据包始终跟随路由表推荐路线，跑 5000 局统计
.\modules\02-packet-runner\build\Release\packet_runner.exe --simulate 5000 --seed 42
```

进入 `runner>` 后最省事的流程：

```text
guide      # 看玩法说明
look       # 看当前位置、邻居风险、当前路由器路由表
go 1       # 去第 1 个邻居（也可以 go r3）
auto       # 懒得操作：一直按 LPM 推荐下一跳自动走完本局
new        # 换一张随机网络再来一局（new <seed> 可指定种子）
quit
```

### 交互示例

```text
[position] src (10.0.0.1)  TTL=12  hops=0
Source host: no routing table; choose an adjacent router.
Neighbours (use 'go <index>' or 'go <name>'):
  [1] r1 (10.0.1.1)        loss 6.3%   congestion 23.3%   <- recommended
  [2] r2 (10.0.1.2)        loss 0.0%   congestion 13.9%

runner> auto
--> src -> r1 (hop 1)
    TTL: 12 -> 11
--> r1 -> r3 (hop 2)
    event: link congestion -> extra -1 TTL
    TTL: 11 -> 9
...
================ RUN RESULT ================
Result     : delivered
Path       : src -> r1 -> r3 -> r5 -> r7 -> dst
Hops       : 5
TTL left   : 5
Score      : 140
```

### 蒙特卡洛输出示例

`--simulate 5000 --seed 42`（`--lang en`）：

```text
Runs                 : 5000
Delivered            : 4158 (83.16%)
Lost packet          : 842 (16.84%)
TTL expired          : 0 (0.00%)
Avg hops (delivered) : 5.00
Avg TTL left         : 5.91
Congestion events    : 4721 (per run 0.94)
Packet-loss events   : 842 (per run 0.17)
```

## 规则

- 每局网络：`src`（层 0）→ 路由器层 1..L（每层 2–3 台）→ `dst`（层 L+1）；相邻层之间有 1–2 条前向链路并保证连通，另有少量同层/相邻层额外链路。
- 每条链路有 `loss_prob ∈ [0, 12%]`、`congestion_prob ∈ [0, 40%]`，按种子随机生成（约 1/5 概率是更危险的链路）。
- 移动消耗：每跳 `TTL -1`；先判定丢包（`rng < loss_prob` 则立即 `LostPacket`，得分 0），再判定拥塞（`rng < congestion_prob` 则额外 `TTL -1`）；`TTL <= 0` 则 `TtlExpired`；到达 `dst` 且 TTL > 0 则 `Delivered`。
- 路由器路由表：`目的 /24 -> BFS 最短路下一跳`（最长匹配）、`10.0.0.0/8 -> 一个备选邻居`、`0.0.0.0/0 -> 一个默认邻居`；`look`/`table` 会显示整张表和 `LPM(dst_ip)` 结果。源主机没有路由表，直接选相邻路由器。
- 得分：`Delivered` 时 `100 + 10 * 剩余TTL - 2 * 跳数`（最低 0）；失败为 0。
- 随机源：`std::mt19937_64`，网络生成和事件判定各自用同一 `seed` 初始化，因此相同 `seed` 得到完全相同的网络、风险和事件序列。

## 本任务目录结构

```text
modules/02-packet-runner/
├── CMakeLists.txt          # 可作为顶层工程独立配置
├── build.ps1               # 本任务独立构建脚本（-Simulate 跑蒙特卡洛演示）
├── README.md
├── ROADMAP.md
├── docs/notes/01-v0.md     # v0 复习笔记 + 自测题
├── include/packet_runner/
│   ├── network.hpp         # 前缀/路由前缀树、网络生成、BFS 下一跳
│   ├── engine.hpp          # Run、事件、得分、Monte Carlo
│   └── i18n.hpp            # 中英文切换
├── src/                    # network.cpp / engine.cpp / i18n.cpp / main.cpp
└── tests/                  # 10 个单元测试（网络不变量、LPM、事件、TTL、可复现）
```
