# 任务 02：《数据包 Roguelike / Packet Runner》

> 单人 Roguelike 冒险。当前状态：**规划中**（尚未启动，暂无可执行目标）。
>
> 这是三个独立任务中的任务 02；与另外两个任务的区分见仓库根 [`TASKS.md`](../../TASKS.md)，里程碑见 [`ROADMAP.md`](ROADMAP.md)。

## 定位

你扮演**一个数据包**，从源主机出发，穿越每局随机生成的网络到达目的主机。

- **树**：每局随机生成的网络拓扑（树/图）+ 路由器上的路由前缀树。
- **概率**：随机事件（丢包、拥塞、NAT、防火墙、ICMP 差错）、随机地图、局外成长与掉落。
- **网络**：把协议行为游戏化——TTL 是生命值，局外解锁 TCP 重传、UDP 加速、DNS 解析、ICMP 探测等能力。

## 边界

- **做**：单包视角的冒险、随机网络生成、概率事件表、局外成长、可复现种子。
- **不做**：VLSM 多子网规划关卡与评分（任务 01）；双人共享地址树博弈（任务 03）。

## 规划玩法

1. 每局从源主机出发，目标是把数据送到目的主机。
2. 每到一个路由器，查看它的路由表（前缀树）并选择下一跳；TTL 随跳数减少。
3. 移动触发概率事件：链路拥塞、随机丢包、TTL 耗尽、NAT 转换、ACL 拦截、ICMP 差错等。
4. 局外解锁“协议能力”（如 TCP 重传 = 一次复活、ICMP 探测 = 查看邻居路由、DNS 解析 = 揭示目的地址）。
5. 每局评分：是否到达、剩余 TTL、经过跳数、触发事件；用固定种子保证可复现。

## 计划目录结构（待创建）

```text
modules/02-packet-runner/
├── CMakeLists.txt      # 占位独立工程；启动后放本任务的库和可执行目标
├── README.md
├── ROADMAP.md
├── include/packet_runner/   # 计划：地图生成、事件、协议能力
├── src/                     # 计划：核心逻辑 + 终端入口
├── tests/                   # 计划：概率事件分布、地图生成、TTL/重传规则
└── docs/notes/              # 计划：复习笔记
```

## 构建状态

本任务目前只有占位 `CMakeLists.txt`，可以独立配置（会打印提示并定义空的 `task_02_status` 目标），不生成可执行文件：

```powershell
$cmake = "C:\游戏制作\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
& $cmake -S modules\02-packet-runner -B modules\02-packet-runner\build
& $cmake --build modules\02-packet-runner\build --config Release
```

也可以从仓库根用 `scripts\build.ps1 -Task 02` 查看状态。
