# 板块一 v4 复习笔记：TCP 长度前缀协议、权威服务端与房间挑战

v4 把任务 01 从单机推到局域网联机：**两三个客户端连到同一个权威服务端，同一回合拿到同一关卡，各自提交 VLSM 方案，服务端统一校验、评分、排名，并支持心跳、断线重连和重放**。

代码落点：

- `include/prefix/net_protocol.hpp`、`src/net_protocol.cpp`：消息序列化与长度前缀帧解码
- `include/prefix/tcp_socket.hpp`、`src/tcp_socket.cpp`：Winsock2 RAII TCP socket
- `include/prefix/arena_server.hpp`、`src/arena_server.cpp`：权威房间服务端
- `src/server_main.cpp`、`src/client_main.cpp`：`prefix_server` / `prefix_client`

## 1. 为什么不能直接 send/recv 一条“消息”

TCP 是**字节流**，不保留应用层消息边界：

- 发送端连续 `send` 两次，接收端可能一次 `recv` 读到两条消息拼在一起（**粘包**）；
- 一条消息也可能被拆成好几次 `recv` 才读完（**拆包**）；
- 接收缓冲区大小由内核决定，不能假设一次 `recv` 就是一条完整消息。

解决方式：**长度前缀（length-prefixed framing）**：

```text
+----------------+---------------------------+
| 4 字节大端长度  |   payload（长度字节）      |
+----------------+---------------------------+
```

为什么用大端（网络字节序）：不同 CPU 字节序不同，协议里统一用网络字节序；`htonl/ntohl` 是 C 网络编程的标准做法。

`FrameDecoder` 的增量处理：

1. `feed(bytes)` 把新到的字节追加到内部缓冲区；
2. 缓冲区 ≥ 4 字节时读出长度，校验 `0 < len <= kMaxFrameSize (1 MiB)`；
3. `has_frame()` 判断缓冲区是否已经凑齐 `4 + len` 字节；
4. `pop_frame()` 取出 payload 并从缓冲区移除；
5. 循环 `while (has_frame())` 就能在一次 `recv` 里处理多条消息，也能处理只到了半条消息的情况；
6. 长度非法（0 或超限）直接把 decoder 标记为 `failed`，服务端发 `ERROR bad_frame` 并断开。

测试 `test_net_protocol.cpp` 覆盖：编码/解码、转义、三帧粘在一起、逐字节喂入、长度头跨两次喂入、零长度/超大长度拒绝。

## 2. 消息序列化

payload 是简单文本：

```text
TYPE\n
key1=value1\n
key2=value2\n
```

- 键不能为空、不能含 `=` 或换行；
- 值里的 `\`、`\n`、`\r` 分别转义为 `\\`、`\n`、`\r`，这样关卡文件的多行文本（`level=...`）也能安全放进字段；
- 解码时反向 unescape，非法转义（悬空 `\`、未知 `\x`）直接判为坏消息。

`Message` 就是一个 `type` + `std::map<std::string,std::string> fields`，够用且没有第三方依赖。

## 3. 协议流程

| 方向 | 类型 | 关键字段 | 说明 |
|---|---|---|---|
| C→S | `HELLO` | `name`, 可选 `token` | 新玩家或带令牌重连 |
| S→C | `WELCOME` | `id`, `name`, `token`, `round`, `phase`, `players` | 发会话令牌；若当前回合进行中且该玩家未提交，紧跟 `ROUND` |
| C→S | `START` | — | 开始新回合（已有进行中的回合则 `ERROR already_playing`） |
| S→C | `ROUND` | `round`, `level_name`, `level` | 广播给所有在线玩家，`level` 是完整关卡文本（转义） |
| C→S | `SUBMIT` | 每个子网一个字段：`hq=192.168.0.0/24` ... | 客户端只提交“方案”，不提交分数 |
| S→C | `SCORED` | `round`, `valid`, `score`, `stars`, `errors` | 服务端权威校验 + `score_plan` 评分 |
| S→C | `ROUND_END` | `round`, `winner`, `leaderboard` | 所有在线玩家都提交后广播；`leaderboard=name:score:stars;...` |
| C→S | `HEARTBEAT` | `seq` | 心跳 |
| S→C | `HEARTBEAT_ACK` | `seq` | 心跳应答 |
| C→S | `REPLAY` | — | 请求重放日志 |
| S→C | `REPLAY` | `data` | 历次提交：`round=1 player=alice valid=1 score=100 ... plan=...` |
| S→C | `ERROR` | `code`, `detail` | `not_authenticated` / `no_round` / `already_submitted` / ... |

权威服务端的关键点：**评分只发生在服务端**。客户端哪怕改客户端程序伪造 `score=100` 也没用，因为协议里根本没有让客户端上传分数的字段；服务端只接受子网→前缀的分配，重新 `parse_prefix` + `score_plan`。

## 4. 服务端并发与状态

`ArenaServer` 的结构：

- 主监听 socket + 一个 **accept 线程**：`select`（50 ms 超时）等待新连接，`accept` 后为每个连接创建一个 `Connection`（含发送互斥锁和独立线程）并登记到 `connections_`；
- 每个连接一个 **handler 线程**：循环 `recv_some(..., 50ms)` → 喂 `FrameDecoder` → 解码 → 处理消息 → `check_heartbeats()`；
- 共享状态（`players_`、`connections_`、`replay_`、回合状态）由一把 `std::mutex` 保护；心跳/回合结束时只做短临界区操作，发送消息时再锁连接自己的 `send_mutex`，避免两个线程同时往一个 socket 写导致帧交错；
- `stop()`：`running_ = false` → 关闭监听 socket → join accept 线程 → 关闭所有客户端 socket → join 所有 handler 线程。析构自动调用 `stop()`。

连接状态：

- `Player`：`id`、`name`、`token`、`connected`、`connection_id`、`last_seen`、`submitted`、`best_score`、`last_score`、`last_stars`、`last_plan`；
- 回合状态：`round_`、`round_active_`；
- 每个玩家跨回合保留 `best_score`，`ROUND_END` 的排行榜按 `best_score` 降序、`id` 升序排；最高分并列则 `winner=draw`；
- 回合结束条件：当前**所有在线玩家**都已 `submitted`。单人测试时提交后立即结束；多人时先提交的人会先收到 `SCORED`，等最后一个在线玩家提交后再一起收到 `ROUND_END`。

## 5. 心跳、超时与断线重连

- 每个玩家记录 `last_seen`；`HEARTBEAT` 到达时更新并回 `HEARTBEAT_ACK`；
- 每个 handler 线程每次循环（至少每 50 ms）检查所有在线玩家，超过 `heartbeat_timeout_ms` 没有动静就标记 `connected=false`、解除连接绑定（旧连接再发业务消息会收到 `not_authenticated`）；
- **会话令牌** `token` 在首次 `WELCOME` 里发给客户端；断线/超时后，客户端再连上来发 `HELLO name=bob token=<token>`，服务端找回原 `Player`（同一个 `id`、保留 `best_score`、`submitted` 状态），并把旧连接标记为失效（`superseded`）；
- 如果当前有进行中的回合且重连玩家还没提交，服务端会立刻补发 `ROUND`；
- 注意：令牌只是会话标识，不是加密认证；局域网学习项目够用，公网需要加 TLS/真正认证。

## 6. 客户端

```powershell
# 交互客户端
modules\01-prefix\build\Release\prefix_client.exe --host 127.0.0.1 --port 5555 --name alice

# 自动模式：连接 → 等 WELCOME → START（若没回合）→ 收到 ROUND → 本地 solve_vlsm → SUBMIT → 等 SCORED + ROUND_END
modules\01-prefix\build\Release\prefix_client.exe --port 5555 --name alice --auto
```

交互命令：

```text
start                 请求开始新回合
auto                  本地求解当前 ROUND 并提交
submit hq=192.168.0.0/24 branch-a=192.168.1.0/25 ...
heartbeat             发送心跳
replay                请求服务端重放日志
quit
```

客户端同样用 `FrameDecoder` 处理服务端帧；`pump_until` 用 50 ms 粒度的 `select` 超时循环等待特定消息（如 `WELCOME`/`ROUND`/`ROUND_END`），避免死等。

## 7. 运行演示

服务端（一个终端）：

```powershell
modules\01-prefix\build\Release\prefix_server.exe --port 5555 --level modules\01-prefix\levels\vlsm-101.net
```

两个客户端（另开终端）：

```powershell
modules\01-prefix\build\Release\prefix_client.exe --port 5555 --name alice
modules\01-prefix\build\Release\prefix_client.exe --port 5555 --name bob
```

也可以脚本化自动对战（两个 `--auto` 客户端先后启动）：

```powershell
$s = Start-Process modules\01-prefix\build\Release\prefix_server.exe -ArgumentList '--port','45678' -PassThru
Start-Sleep -Milliseconds 500
Start-Process modules\01-prefix\build\Release\prefix_client.exe -ArgumentList '--port','45678','--name','alice','--auto' -Wait
Start-Process modules\01-prefix\build\Release\prefix_client.exe -ArgumentList '--port','45678','--name','bob','--auto' -Wait
Stop-Process -Id $s.Id -Force
```

自动客户端输出示例（单人先跑完第 1 回合，第二个人进来后一起进入第 2 回合）：

```text
Connected to 127.0.0.1:45678 as alice
[server] WELCOME id=1 name=alice phase=waiting players=1 round=0 token=...
[server] ROUND level=<194 chars> level_name=vlsm-101 round=1
[server] SCORED errors= round=1 score=100 stars=3 valid=1
[server] ROUND_END leaderboard=alice:100:3 round=1 winner=alice
```

## 8. 测试

v4 新增 8 个测试（总数 92）：

- `test_net_protocol.cpp`（6 个）：转义、消息编解码、坏 payload、大端长度帧、粘包/拆包逐字节、零长度/超大长度拒绝；
- `test_arena_server.cpp`（2 个）：真实 loopback TCP 的多人整回合流程（注册、开始、权威评分、拒绝缺子网方案、排行榜、心跳、重放、令牌重连、平局判定）以及单人回合 + 心跳超时 + 重连。

## 9. 自测题

1. TCP 粘包和拆包分别是怎么产生的？为什么“每条消息后加 `\n` 再按行读”在关卡文件文本本身含换行时容易出问题？
2. 长度前缀为什么选 4 字节大端？如果长度字段被攻击者改成 `0xFFFFFFFF`，`FrameDecoder` 应该怎么处理？
3. `FrameDecoder::feed` 收到“半条消息”时返回什么？什么时候 `has_frame()` 才为真？
4. 消息里的值为什么要转义 `\`、`\n`、`\r`？不转义的话 `level=` 字段会怎样破坏协议？
5. 为什么 `score` 必须由服务端计算？如果让客户端在 `SUBMIT` 里带上 `score`，会有什么作弊方式？
6. 心跳的作用是什么？如果没有心跳，服务端怎么知道一个客户端已经掉线？TCP keepalive 和业务心跳有什么区别？
7. 断线重连为什么用 `token` 而不是只靠 `name`？服务端重连时做了哪几件事？
8. 回合结束条件“所有在线玩家都提交”在玩家掉线不提交时会怎样？如何设计超时自动结束回合？
9. 服务端每个连接一个线程 + 一把全局状态锁，有什么潜在瓶颈？如果改用单线程 `select` 事件循环需要改哪些数据结构？
10. `ROUND_END` 里的排行榜是按什么排序的？并列最高分为什么判 `draw`？重放日志里应该记录哪些信息才足以还原一局？
11. 握手、回合、评分、重连里，哪些步骤是幂等的？重复发送 `START` 或 `SUBMIT` 时服务端分别如何响应？

## 10. 已知边界与下一步

- 目前协议是**明文**、无认证/加密，面向本地局域网学习；公网部署需要 TLS、输入限长/频率限制、真正的账号体系。
- 服务端每个连接一个阻塞线程 + `select` 超时的简单模型；高并发可换成单线程 `select`/IOCP 或 asyncio 风格事件循环。
- 回合结束没有“超时强制结算”，掉线未提交的玩家被标记离线后，其余在线玩家提交即可结束；可以加回合计时器（服务端使用单调时钟）。
- 下一步可做：房间/匹配列表、观战、排行榜持久化、把运营模拟结果也作为联机评分内容、或者任务 02 的启动。
