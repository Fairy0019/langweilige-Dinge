# langweilige Dinge

用 C++ 做游戏，顺便复习**数据结构、概率论、计算机网络**。仓库按三个游戏板块组织，共用同一套工程规范，但每个板块独立构建、独立推进。

| 板块 | 目录 | 状态 | 关键词 |
|---|---|---|---|
| 01 《前缀 / Prefix》 | [`modules/01-prefix`](modules/01-prefix) | **v0 已完成**（无头模拟核心 + CLI + 测试） | 地址前缀树、最长前缀匹配、泊松流量、排队与丢包 |
| 02 《数据包 Roguelike》 | [`modules/02-packet-runner`](modules/02-packet-runner) | 规划中 | 随机网络、协议能力、事件概率 |
| 03 《根 / Rooted》 | [`modules/03-rooted`](modules/03-rooted) | 规划中 | 地址树对战、前缀圈地、联机 |

完整规划见 [`docs/ROADMAP.md`](docs/ROADMAP.md)，板块一 v0 的复习笔记见 [`docs/notes/01-prefix-v0.md`](docs/notes/01-prefix-v0.md)。

## 快速开始

环境：Windows + Visual Studio（含 CMake 组件）或任意带 CMake 的 C++20 工具链。

```powershell
# 一键构建 + 跑测试（自动寻找 cmake）
powershell -ExecutionPolicy Bypass -File scripts/build.ps1

# 构建后直接跑演示
powershell -ExecutionPolicy Bypass -File scripts/build.ps1 -Run
```

手动构建（本机 VS 2026 自带 CMake 的路径）：

```powershell
$cmake = "C:\游戏制作\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
& $cmake -S . -B build -G "Visual Studio 18 2026" -A x64
& $cmake --build build --config Release
& "C:\游戏制作\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe" --test-dir build -C Release --output-on-failure
```

## 板块一 v0：无头网络模拟器

`prefix_sim` 读取一个场景文件（或使用内置 `demo-office`），按泊松过程发包，逐跳模拟路由器的**最长前缀匹配**、链路**串行化 + 传播时延**、FIFO 队列与丢包，最后输出送达率、丢包原因、时延分位数等统计。

```powershell
build\modules\01-prefix\Release\prefix_sim.exe --show
build\modules\01-prefix\Release\prefix_sim.exe scenarios\demo-office.net --packets 5000 --seed 7 --rate 1500
build\modules\01-prefix\Release\prefix_sim.exe --help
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

### 场景文件格式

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

## 仓库结构

```text
.
├── CMakeLists.txt
├── docs/
│   ├── ROADMAP.md
│   └── notes/01-prefix-v0.md
├── modules/
│   ├── 01-prefix/            # 板块一：核心库、CLI、测试
│   ├── 02-packet-runner/     # 板块二：占位说明
│   └── 03-rooted/            # 板块三：占位说明
├── scenarios/demo-office.net
└── scripts/build.ps1
```
