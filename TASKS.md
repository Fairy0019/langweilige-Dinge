# 三个任务的区分

仓库里有三个**互相独立**的游戏/模拟器任务。它们共享同一个复习目标（数据结构、概率论、计算机网络）和工程规范，但玩法、代码、构建、文档、关卡数据全部独立：任何一个都可以单独推进、单独构建，删掉其中一个不会影响另外两个。

## 一览

| | 任务 01 《前缀 / Prefix》 | 任务 02 《数据包 Roguelike》 | 任务 03 《根 / Rooted》 |
|---|---|---|---|
| 目录 | `modules/01-prefix/` | `modules/02-packet-runner/` | `modules/03-rooted/` |
| 状态 | **v4 已完成（含 TLS/认证/房间/计时器）** | **v0 终端原型已完成，可玩** | 规划中 |
| 类型 | 网络规划解谜 + 流量模拟（单机） | 单人 Roguelike 冒险 | 双人地址树博弈（先单机原型，后联机） |
| 视角 | 网络管理员 | 一个数据包 | 自治系统运营者 |
| 核心循环 | 看子网需求 → 分配 CIDR → 路由聚合 → 评分迭代 | 选下一跳 → 处理随机事件 → 到达/丢包 → 局外解锁 | 分裂前缀 → 占地址块 → 承接随机流量 → 对抗得分 |
| “树”是什么 | 二叉前缀树：地址空间切分、LPM、路由聚合 | 随机网络拓扑 + 路由前缀树 | 棋盘本身：从 `/0` 开始分裂的地址树 |
| 概率论怎么用 | 泊松/MMPP 到达、Zipf 目的分布、置信区间、Wilson 区间、卡方检验 | 事件概率、随机地图/掉落、重传与到达模型 | 随机流量需求、匹配与胜率统计 |
| 网络重点 | IPv4/CIDR/VLSM、IPv6、LPM、路由聚合、ACL、NAT、RIP/OSPF、DNS 域名树、VLAN/STP、CDN LRU、TCP 长度前缀帧/权威服务端/心跳重连/重放 | TTL、ICMP、TCP/UDP 行为、DNS、NAT 等协议的游戏化 | 前缀分配、路由聚合、路由泄漏；后续 TCP 联机同步 |
| 是否联机 | 已支持局域网权威房间/排行榜联机（v4：`prefix_server` + `prefix_client`，可选 SChannel TLS、PBKDF2 认证、多房间、回合计时器） | 单机为主 | 联机是核心目标之一（回合制同步） |
| 入口 | `prefix_plan.exe`、`prefix_sim.exe`、`prefix_lab.exe`、`prefix_server.exe`、`prefix_client.exe` | `packet_runner.exe`（终端原型，含 `--simulate`） | 待定（先纸面/终端原型） |
| 独立构建 | `modules/01-prefix/build.ps1` 或 `cmake -S modules/01-prefix -B build` | `modules/02-packet-runner/build.ps1` 或 `cmake -S modules/02-packet-runner -B build` | 占位 CMakeLists，暂无可执行目标 |
| 详细说明 | [`modules/01-prefix/README.md`](modules/01-prefix/README.md) | [`modules/02-packet-runner/README.md`](modules/02-packet-runner/README.md) | [`modules/03-rooted/README.md`](modules/03-rooted/README.md) |

## 边界：每个任务不做什么

- **任务 01 不做**：Roguelike 随机地图/掉落、双人对抗。它只专注“规划一个静态网络，再用概率流量模拟验证规划好坏”。
- **任务 02 不做**：VLSM 多子网规划关卡、双人对抗。它只专注“单个数据包如何在随机网络里生存并到达目的地”。
- **任务 03 不做**：成体系的单人关卡、解谜评分。它只专注“两个玩家在共享地址树上如何博弈”。

## 独立性约定

1. **目录自包含**：每个任务的代码、头文件、测试、关卡/场景、笔记、路线图都在自己的 `modules/0x-.../` 下。
2. **独立构建**：每个任务的 `CMakeLists.txt` 都能单独作为顶层工程配置；根 `CMakeLists.txt` 只负责按开关编排三个子目录。
3. **互不引用**：任务之间不互相 `#include`、不共享源文件。将来如果确实需要公共库，单独建 `common/` 并显式引入，而不是悄悄耦合。
4. **可单独删除**：删掉任意一个任务目录（以及根 CMake 中对应的一行）后，其余任务仍能正常配置、构建、测试。
5. **文档分开**：每个任务有自己的 `README.md`、`ROADMAP.md`、`docs/notes/`；根 `docs/ROADMAP.md` 只是索引。
6. **状态分开**：每个任务各自记录进度，不要求三个任务同步推进；当前只启动了任务 01。

## 建议推进顺序

1. 任务 01：v0–v4 已全部完成（v3 协议机制 + v4 局域网权威服务端联机 + 中英文切换/交互导览）。
2. 任务 02：v0 终端原型已完成（随机网络、前缀树路由、概率事件、蒙特卡洛）；下一步做 v1 概率事件系统与 v2 协议能力。
3. 任务 03：待启动，先做纸面/终端博弈原型验证趣味性，最后才考虑联机。
