# 任务 01 上手指南（启动后不再一脸懵）

这份指南只做一件事：带你**一步步把它跑起来、玩明白**。所有命令默认在仓库根目录执行：

```powershell
cd "C:\Users\20181\Desktop\langweilige Dinge"
```

---

## 0. 先构建

```powershell
powershell -ExecutionPolicy Bypass -File modules\01-prefix\build.ps1
```

看到 `100% tests passed` 就好。所有程序都在 `modules\01-prefix\build\Release\`。

### 0.5 中文 / English 切换

所有任务 01 的程序（`prefix_plan`、`prefix_sim`、`prefix_lab`、`prefix_server`、`prefix_client`）都支持：

- **默认跟随系统界面语言**：中文 Windows 自动显示中文，其他系统自动英文；
- **交互中直接切换**：在 `prefix>` 或 `arena>` 提示符下输入 `language` 回车，立即在中英文之间互换；输入 `language en` 或 `language zh` 直接指定语言（不用重启程序）；
- **命令行切换**：启动时加 `--lang zh` 或 `--lang en`（可以放在任意位置）；
- **环境变量**：`$env:PREFIX_LANG = "zh"` 或 `"en"`（优先级低于 `--lang`）。

```powershell
# 强制中文
.\modules\01-prefix\build\Release\prefix_plan.exe --lang zh
# 强制英文（本文档里的示例输出都是英文模式）
.\modules\01-prefix\build\Release\prefix_plan.exe --lang en
# 只对当前 PowerShell 窗口生效
$env:PREFIX_LANG = "zh"
```

---

## 1. 单机规划：`prefix_plan`

### 1.1 启动并跟着导览走（推荐第一次这样做）

```powershell
.\modules\01-prefix\build\Release\prefix_plan.exe
```

启动后会看到关卡表和一段欢迎提示。直接输入：

```text
guide
```

然后**每按一次回车**看下一步，导览会带你经历 5 步：

1. 解释关卡表每一列是什么意思、规则是什么、分数怎么算；
2. 让求解器填一个最优方案，并展示分配表；
3. 画出前缀树，解释 `[aggregated route]`（路由聚合）；
4. 自动提交并展示规划分；
5. 把操作台交还给你，列出最常用的命令。

在导览的“Press Enter to continue”处输入 `q` 再回车，可以提前退出导览。

### 1.2 自己动手玩（默认关卡 `vlsm-101`）

退出导览后还在 `prefix>` 提示符下，可以按这个顺序试：

```text
reset                          # 清空，从零开始
alloc hq 192.168.0.0/24        # 给 hq 分一个 /24（254 个可用主机，够 200 台）
alloc branch-a 192.168.1.0/25  # 给 branch-a 分一个 /25（126 个可用主机，够 100 台）
alloc branch-b 192.168.1.128/25
alloc dmz 192.168.2.0/27
alloc guest 192.168.2.32/28
alloc wan-link 192.168.2.48/31
tree                           # 看前缀树
submit                         # 校验 + 打分
```

想偷懒/对答案：

```text
auto
```

它会自动填最优方案并打印分数。想看某个子网怎么分配就 `list`，想换掉就 `unalloc <子网>` 再 `alloc`。

### 1.3 关卡表怎么看

```text
#   Subnet          Need  Allocated            Usable  Addrs  Waste  Status
1   hq               200  192.168.0.0/24          254    256     56  ok
```

- **Need**：这个子网至少需要多少台可用主机。
- **Allocated**：你分配的 CIDR；`-` 表示还没分配（missing）。
- **Usable**：这个 CIDR 里可用主机数：`/24` 有 254，`/25` 有 126，`/26` 有 62，`/27` 有 30，`/28` 有 14，`/31` 有 2（RFC 3021 点对点），`/32` 有 1。
- **Addrs**：整个地址块大小（含网络地址/广播地址）。
- **Waste**：`Addrs - Need`。比如 hq 的 `/24` 有 256 个地址，需要 200 台，浪费 56。
- **Status**：`ok` / `missing` / `too small` / `outside base` / `overlaps <子网>`。

**规则**：每个分配必须（1）在基地址块内，（2）Usable ≥ Need，（3）不同子网不能重叠。`alloc` 时会立刻检查，`submit` 时再整体检查。

**分数**：

- 规划分（0–100）= `70 * min(1, 最优分配/你的分配) + 30 * min(1, 最优路由数/你的聚合路由数)`；
- 路由聚合：两个“兄弟前缀”（例如 `192.168.1.0/25` 和 `192.168.1.128/25`）可以合并成一条 `192.168.1.0/24` 路由；连续合并后剩下的条数越少越好；
- 3 星 = 零额外浪费（没有比最优多占地址）且路由数不高于最优；2 星 = 额外浪费不超过最优的 25%；否则 1 星。

### 1.4 运营关卡（规划 + 流量模拟）

```powershell
.\modules\01-prefix\build\Release\prefix_plan.exe .\modules\01-prefix\levels\branch-office.net
```

和上面玩法一样（同样可以先 `guide`，或直接 `auto` 再 `submit`），区别是 `submit` 还会自动：

1. 根据你的分配生成主机、路由器和链路；
2. 用 OSPF 或 RIP 生成每台路由器的路由表；
3. 按概率流量模型发 1000 个包做模拟；
4. 输出 `== Operations ==` 报告，并把规划分和运营分合成总分：

```text
operations_score = 100 * 送达率 * min(1, 目标 p95 / 实际 p95)
total_score      = 0.4 * 规划分 + 0.6 * 运营分
```

`guide` 导览在运营关卡会自动解释并运行这一步。

### 1.5 `prefix_plan` 命令速查

| 命令 | 作用 |
|---|---|
| `guide` | 5 步交互导览（第一次玩就敲它） |
| `language` | 中英文互换；`language en` / `language zh` 直接指定 |
| `list` / `show` | 显示关卡表和当前分配 |
| `alloc <子网> <cidr>` | 分配/覆盖一个前缀，例如 `alloc hq 192.168.0.0/24` |
| `unalloc <子网>` | 删除某个子网的分配 |
| `auto` | 求解器自动填最优方案并显示报告 |
| `tree` | 画二叉前缀树（含聚合路由标注） |
| `run` | 仅重新运行运营模拟（需要关卡带 operations 段） |
| `submit` / `check` | 校验 + 打分（运营关卡会接着跑模拟） |
| `reset` | 清空所有分配 |
| `help` | 列出所有命令 |
| `quit` | 退出 |

非交互模式：`prefix_plan.exe [关卡文件] --auto` 直接打印自动求解报告。

---

## 2. 其他单机小演示（可选，30 秒）

```powershell
# 看流量模拟：2000 个包在 demo-office 拓扑里的送达率、时延、丢包
.\modules\01-prefix\build\Release\prefix_sim.exe --show

# 看 ACL 防火墙：r2 拒绝 h3，约一半包被 acl_denied
.\modules\01-prefix\build\Release\prefix_sim.exe .\modules\01-prefix\scenarios\acl-demo.net --packets 2000 --seed 42

# 看 NAT：公网 VIP 203.0.113.80 被翻译到内网 web
.\modules\01-prefix\build\Release\prefix_sim.exe .\modules\01-prefix\scenarios\nat-demo.net --packets 500 --seed 42

# 概率 / 数据结构演示
.\modules\01-prefix\build\Release\prefix_lab.exe mmpp 100 1000 2 8 200000 99
.\modules\01-prefix\build\Release\prefix_lab.exe cdn 10 100 50000 1.0 42
.\modules\01-prefix\build\Release\prefix_lab.exe ipv6
.\modules\01-prefix\build\Release\prefix_lab.exe stp
.\modules\01-prefix\build\Release\prefix_lab.exe dns
```

每个命令都会打印一小段结果；看不懂参数可以运行 `prefix_lab.exe help`、`prefix_sim.exe --help`。

---

## 3. 联机对战：从零开始（先明文，不上来就 TLS）

需要开 **3 个 PowerShell 窗口**（Windows Terminal 可以开 3 个标签）。每个窗口都先：

```powershell
cd "C:\Users\20181\Desktop\langweilige Dinge"
```

### 3.1 启动服务端（窗口 1）

```powershell
.\modules\01-prefix\build\Release\prefix_server.exe --port 5555 --heartbeat-timeout 600000 --round-timeout 120000
```

看到下面几行就成功了（窗口会被占住，关掉窗口或 Ctrl+C 停止）：

```text
Prefix Arena authoritative server
Listening on 0.0.0.0:5555 (level: vlsm-101)
Transport: plain TCP | auth: open | round timeout: 120000 ms | heartbeat timeout: 600000 ms
```

> `--heartbeat-timeout 600000` 是给手动玩留足够时间：默认 5 秒没心跳服务器就认为你掉线了。`--round-timeout 120000` 表示 2 分钟没提交自动结算，设为 `0` 关闭计时器。

### 3.2 启动两个玩家（窗口 2、窗口 3）

窗口 2：

```powershell
.\modules\01-prefix\build\Release\prefix_client.exe --port 5555 --name alice
```

窗口 3：

```powershell
.\modules\01-prefix\build\Release\prefix_client.exe --port 5555 --name bob
```

每个客户端连上后会打印 `WELCOME`，然后自动显示一段 `QUICK GUIDE`，提示你接下来该敲什么。

### 3.3 跟着敲一遍

在 **alice** 的 `arena>` 下依次输入：

```text
rooms
```

你会看到：

```text
[server] ROOM_LIST count=1 rooms=1:lobby:1:waiting
```

（先等 bob 也连上会变成 `1:lobby:2:waiting`）

想开一个自己的房间（可选，不建就直接在大厅玩）：

```text
create office
```

alice 会看到 `ROOM_JOINED room=2 name=office`。然后去 **bob** 的窗口输入：

```text
join 2
```

bob 也进入 `room=2 (office)`。（如果没有建房间，两个人都留在大厅 `1:lobby` 也一样玩。）

任意一人输入（比如 alice）：

```text
start
```

两个窗口都会收到 `ROUND`，并且客户端会帮你打印关卡摘要：

```text
[server] ROUND level=<194 chars> level_name=vlsm-101 round=1 timeout_ms=120000
[client] Level vlsm-101: base 192.168.0.0/22; subnets: hq(200) branch-a(100) branch-b(100) dmz(25) guest(10) wan-link(2)
[client] Type 'auto' to solve and submit, 'showlevel' for the full level text,
         or 'submit <subnet>=<cidr> ...' to do it by hand.
```

现在 **alice 和 bob 都输入**：

```text
auto
```

`auto` 会自动：本地求解最优 VLSM 方案 → 提交给服务端 → 等服务端评分。你会看到：

```text
[server] SCORED errors= round=1 score=100 stars=3 valid=1
[server] ROUND_END leaderboard=alice:100:3; bob:100:3 reason=all_submitted round=1 winner=draw
[client] This round is a draw.
```

（如果只有你一个人提交过，`ROUND_END` 会等另一个人也提交后才出现；超过 `--round-timeout` 则自动超时结算。）

其他常用命令：

```text
replay        # 看所有人的提交记录
showlevel     # 看当前关卡的完整文本
rooms         # 看房间列表
leave         # 离开当前房间
start         # 再来一回合
heartbeat     # 保活（心跳）
quit          # 退出客户端
```

手动提交（不靠 `auto`）：先 `showlevel` 看子网，再输入例如：

```text
submit hq=192.168.0.0/24 branch-a=192.168.1.0/25 branch-b=192.168.1.128/25 dmz=192.168.2.0/27 guest=192.168.2.32/28 wan-link=192.168.2.48/31
```

### 3.4 自动客户端（不想手动敲）

服务端开好后，另一个窗口直接：

```powershell
.\modules\01-prefix\build\Release\prefix_client.exe --port 5555 --name alice --auto
```

它会自动开始/加入回合、求解、提交、打印结果后退出。想体验两人同回合，就开两个窗口尽量同时运行 `--auto`（或者用 `--room <id>` 指定房间）。

---

## 4. TLS + 密码认证版联机

先按第 3 节用明文玩通，再试这个完整版。

**窗口 1：生成用户文件**（只需一次，文件在仓库根目录，不要提交到 git）：

```powershell
.\modules\01-prefix\build\Release\prefix_lab.exe users add .\users.txt alice wonderland 10000
.\modules\01-prefix\build\Release\prefix_lab.exe users add .\users.txt bob builder 10000
.\modules\01-prefix\build\Release\prefix_lab.exe users list .\users.txt
```

**窗口 1：启动 TLS + 认证服务端**：

```powershell
.\modules\01-prefix\build\Release\prefix_server.exe `
  --port 5555 `
  --tls `
  --cert .\modules\01-prefix\certs\server.pfx `
  --cert-password prefix-dev `
  --users .\users.txt `
  --heartbeat-timeout 600000 `
  --round-timeout 120000
```

看到：

```text
Transport: TLS 1.2 (SChannel) | auth: password (PBKDF2) | round timeout: 120000 ms | heartbeat timeout: 600000 ms
```

**窗口 2 / 3：TLS 客户端**：

```powershell
.\modules\01-prefix\build\Release\prefix_client.exe `
  --port 5555 --name alice --password wonderland `
  --tls --cacert .\modules\01-prefix\certs\server.crt
```

```powershell
.\modules\01-prefix\build\Release\prefix_client.exe `
  --port 5555 --name bob --password builder `
  --tls --cacert .\modules\01-prefix\certs\server.crt
```

连接成功时会显示：

```text
Connected to 127.0.0.1:5555 as alice (TLS)
...
[client] You are alice (id=1) in room 1 (lobby).
```

后面的操作（`rooms/create/join/start/auto/replay/quit`）和第 3 节完全一样。

- `--cert` 是给服务端的 **PFX** 文件（`.pfx`），口令是 `prefix-dev`（仅测试证书，见 `modules/01-prefix/certs/README.md`）；
- `--cacert` 是给客户端固定（pinning）的服务器证书 `.crt`；
- 密码错误会被服务端拒绝：`ERROR code=auth_failed`，客户端退出；
- 手动玩时请保留 `--heartbeat-timeout 600000`；`--auto` 模式几秒内就结束，用默认值也行。

### 4.1 TLS 自动模式

```powershell
.\modules\01-prefix\build\Release\prefix_client.exe `
  --port 5555 --name alice --password wonderland `
  --tls --cacert .\modules\01-prefix\certs\server.crt --auto
```

---

## 5. 客户端命令速查

| 命令 | 作用 |
|---|---|
| `rooms` | 列出房间（`id:名字:在线人数:状态`） |
| `create <name>` | 创建并加入新房间（如 `create office`） |
| `join <id>` | 加入房间（如 `join 2`） |
| `leave` | 离开当前房间 |
| `start` | 在当前房间开始新回合（回合进行中会报 `already_playing`） |
| `auto` | 没有回合时自动 `start`，然后本地求解并提交；已有回合时直接提交最优解 |
| `showlevel` | 打印当前关卡的完整文本 |
| `submit <子网>=<cidr> ...` | 手动提交方案（只发方案，分数由服务端算） |
| `replay` | 查看服务端重放记录 |
| `heartbeat` | 发一次心跳并等 `HEARTBEAT_ACK` |
| `guide` | 再打印一次快速指南 |
| `language` | 中英文互换；`language en` / `language zh` 直接指定 |
| `help` | 命令列表 |
| `quit` | 断开并退出（会话令牌仍可重连） |

---

## 6. 遇到问题怎么办

| 现象 | 原因/解决 |
|---|---|
| `cannot connect to 127.0.0.1:5555` | 服务端没启动、端口不一致，或服务端还在启动中。确认窗口 1 显示 `Listening on ...:5555`。 |
| 提示 `--port requires ...` / 参数错误 | 端口是 0–65535 的整数，密码/名字不要带空格；路径有空格时用双引号包起来。 |
| 待了一会儿再敲命令报 `not_authenticated` | 超过心跳超时被判定离线。重启服务端时加 `--heartbeat-timeout 600000`，或隔几秒敲一次 `heartbeat`。 |
| `error: TLS handshake failed` / `cannot initialize TLS client` | 服务端要加 `--tls --cert ... --cert-password prefix-dev`；客户端 `--cacert` 要指到 `server.crt` 且路径正确。 |
| `ERROR code=auth_failed` | 用户名不在 `users.txt`、密码不对；注意 `users.txt` 里是 `alice:wonderland`、`bob:builder` 这种对应关系。 |
| `ERROR code=room_full` | 房间达到 `--max-room-players`（默认 16），换房间或让服务端调大上限。 |
| `ERROR code=not_in_room` | 你 `leave` 了房间还没重新 `join`/`create`。 |
| `ERROR code=no_round` | 还没人 `start`，先让一个人敲 `start`（或直接对没有回合的房间敲 `auto`）。 |
| `ERROR code=already_playing` | 当前房间有一回合还没结束（有人在等提交或等超时）；等它结束再 `start`。 |
| 端口 5555 被占用 | 换端口，比如 5556：服务端和两个客户端都改 `--port 5556`。 |
| 想看所有参数 | 每个程序加 `--help`：`prefix_plan.exe --help`、`prefix_server.exe --help`、`prefix_client.exe --help`、`prefix_sim.exe --help`、`prefix_lab.exe help`。 |

---

## 7. 想深入看原理

- 整体说明：`modules/01-prefix/README.md`
- v1 规划：`docs/notes/01-prefix-v1.md`
- v2 运营与概率：`docs/notes/01-prefix-v2.md`
- v3 进阶机制：`docs/notes/01-prefix-v3.md`
- v4 联机 + TLS/认证/房间/计时器：`docs/notes/01-prefix-v4.md`
