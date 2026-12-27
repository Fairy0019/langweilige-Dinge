# langweilige Dinge

用 C++ 做游戏，顺便复习**数据结构、概率论、计算机网络**。

仓库包含**三个互相独立的任务**：每个任务有自己的代码、构建、文档、关卡数据和测试，可以单独推进、单独构建。任务之间的区别、边界和独立规则见 [`TASKS.md`](TASKS.md)。

## 三个任务

| 任务 | 目录 | 状态 | 说明 |
|---|---|---|---|
| 01 《前缀 / Prefix》 | [`modules/01-prefix`](modules/01-prefix) | **v4 已完成（含 TLS/认证/房间/计时器）** | [上手指南](modules/01-prefix/docs/TUTORIAL.md) · [README](modules/01-prefix/README.md) · [ROADMAP](modules/01-prefix/ROADMAP.md) · [笔记](modules/01-prefix/docs/notes/) |
| 02 《数据包 Roguelike》 | [`modules/02-packet-runner`](modules/02-packet-runner) | **v0 终端原型已完成，可玩** | [README](modules/02-packet-runner/README.md) · [ROADMAP](modules/02-packet-runner/ROADMAP.md) · [笔记](modules/02-packet-runner/docs/notes/01-v0.md) |
| 03 《根 / Rooted》 | [`modules/03-rooted`](modules/03-rooted) | 规划中 | [README](modules/03-rooted/README.md) · [ROADMAP](modules/03-rooted/ROADMAP.md) |

## 快速开始（任务 01、02 可构建）

```powershell
# 独立构建任务 01：构建 + 测试
powershell -ExecutionPolicy Bypass -File modules\01-prefix\build.ps1

# 独立构建任务 01，并运行 VLSM 自动求解演示
powershell -ExecutionPolicy Bypass -File modules\01-prefix\build.ps1 -Plan

# 独立构建任务 01，并运行流量模拟演示
powershell -ExecutionPolicy Bypass -File modules\01-prefix\build.ps1 -Run

# 独立构建任务 02 + 测试 + 蒙特卡洛演示
powershell -ExecutionPolicy Bypass -File modules\02-packet-runner\build.ps1 -Simulate

# 玩任务 02 终端原型（输入 guide 看玩法）
.\modules\02-packet-runner\build\Release\packet_runner.exe

# 从仓库根编排构建全部任务（任务 03 仍是占位工程）
powershell -ExecutionPolicy Bypass -File scripts\build.ps1

# 等价于上面的任务 01 / 任务 02 独立构建
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Task 01 -Plan
powershell -ExecutionPolicy Bypass -File scripts\build.ps1 -Task 02
```

也可以脱离脚本直接构建单个任务：

```powershell
$cmake = "C:\游戏制作\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
& $cmake -S modules\01-prefix -B modules\01-prefix\build
& $cmake --build modules\01-prefix\build --config Release
modules\01-prefix\build\Release\prefix_plan.exe --auto
```

第一次玩任务 01：先看 [`modules/01-prefix/docs/TUTORIAL.md`](modules/01-prefix/docs/TUTORIAL.md)（一步步引导）；完整玩法、关卡/场景格式和输出示例见 [`modules/01-prefix/README.md`](modules/01-prefix/README.md)。任务 01 的所有程序都支持中文/英文切换：默认跟随系统语言，也可加 `--lang zh` / `--lang en` 或设置 `PREFIX_LANG` 环境变量。

任务 02 直接运行 `packet_runner.exe`（默认中文系统显示中文），进去先敲 `guide`；玩法、命令和 `--simulate` 蒙特卡洛说明见 [`modules/02-packet-runner/README.md`](modules/02-packet-runner/README.md)。

## 目录约定

```text
.
├── TASKS.md                 # 三个任务的区别、边界与独立规则
├── CMakeLists.txt           # 只做编排：按开关加入三个独立子工程
├── docs/ROADMAP.md          # 只做索引：指向各任务自己的 ROADMAP
├── scripts/build.ps1        # 仓库级构建脚本（支持 -Task 01/02/03/all）
└── modules/
    ├── 01-prefix/           # 任务 01：完整工程 + 独立 build.ps1 + 自有文档/关卡/场景
    ├── 02-packet-runner/    # 任务 02：v0 终端原型工程 + 独立 build.ps1 + 文档/测试
    └── 03-rooted/           # 任务 03：README + ROADMAP + 占位 CMakeLists
```

每个任务目录都是自包含的；任务之间不共享代码、不互相引用。
