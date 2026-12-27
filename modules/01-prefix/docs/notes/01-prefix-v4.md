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
| C→S | `HELLO` | `name`, 可选 `password` / `token` / `room` | 新玩家（或密码登录）、带令牌重连、可选加入房间 |
| S→C | `WELCOME` | `id`, `name`, `token`, `round`, `phase`, `room`, `room_name`, `players` | 发会话令牌；若当前回合进行中且该玩家未提交，紧跟 `ROUND` |
| C→S | `ROOMS` | — | 请求房间列表 |
| S→C | `ROOM_LIST` | `rooms`, `count` | `id:name:connected:phase;...` |
| C→S | `CREATE_ROOM` | `name` | 创建并加入新房间 |
| C→S | `JOIN_ROOM` | `room` | 加入指定房间（不存在 `room_not_found`，满员 `room_full`） |
| C→S | `LEAVE_ROOM` | — | 离开当前房间（之后 `START` 返回 `not_in_room`） |
| S→C | `ROOM_JOINED` | `room`, `name`, `phase` | 成功创建/加入房间 |
| S→C | `LEFT_ROOM` | `room` | 已离开房间 |
| C→S | `START` | — | 在当前房间开始新回合（已有进行中的回合则 `ERROR already_playing`） |
| S→C | `ROUND` | `round`, `level_name`, `level`, `timeout_ms` | 广播给房间内的在线玩家，`level` 是完整关卡文本（转义） |
| C→S | `SUBMIT` | 每个子网一个字段：`hq=192.168.0.0/24` ... | 客户端只提交“方案”，不提交分数 |
| S→C | `SCORED` | `round`, `valid`, `score`, `stars`, `errors` | 服务端权威校验 + `score_plan` 评分；超时未提交为 `round timeout` |
| S→C | `ROUND_END` | `round`, `winner`, `leaderboard`, `reason` | 房间内在线玩家都提交或计时器到期后广播；`leaderboard=name:score:stars;...` |
| C→S | `HEARTBEAT` | `seq` | 心跳 |
| S→C | `HEARTBEAT_ACK` | `seq` | 心跳应答 |
| C→S | `REPLAY` | — | 请求重放日志 |
| S→C | `REPLAY` | `data` | 历次提交：`round=1 player=alice valid=1 score=100 ... plan=...` |
| S→C | `ERROR` | `code`, `detail` | `auth_failed` / `not_authenticated` / `no_round` / `not_in_room` / `room_full` / `room_not_found` / `already_submitted` / ... |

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

## 7. v4 打磨：TLS、认证、房间列表、回合计时器

### 7.1 TLS（Windows SChannel）

- `transport.hpp` 抽出 `Transport` 接口（`TcpTransport` 与 `TlsTransport`），服务端和客户端不用关心底层是明文还是 TLS；
- `tls_socket.*` 用 Windows 自带的 **SChannel** 实现 TLS 1.2，无第三方依赖：
  - 服务端 `TlsServerContext`：`PFXImportCertStore` 载入 PFX → `CertFindCertificateInStore` → `AcquireCredentialsHandle(SECPKG_CRED_INBOUND)`；
  - 客户端 `TlsClientContext`：`AcquireCredentialsHandle(SECPKG_CRED_OUTBOUND)` + `SCH_CRED_MANUAL_CRED_VALIDATION`；握手完成后用 `QueryContextAttributes(SECPKG_ATTR_REMOTE_CERT_CONTEXT)` 取出服务器证书，与 `--cacert` 指定的 PEM 解码出的 DER 字节做**证书固定（pinning）**，不一致就拒绝连接；
  - 握手循环处理 `SEC_I_CONTINUE_NEEDED`、`SEC_E_INCOMPLETE_MESSAGE`、`SEC_I_COMPLETE_NEEDED/AND_CONTINUE`，并把 `SECBUFFER_EXTRA` 留到下一轮；
  - 握手后 `QueryContextAttributes(SECPKG_ATTR_STREAM_SIZES)` 得到包头/最大负载/包尾长度；`send_all` 用 `EncryptMessage` 分块加密，`recv_some` 用 `DecryptMessage` 解密并把 `SECBUFFER_EXTRA` 留给下一次记录（对应 TCP 流里的多条 TLS record）。
- 测试证书在 `certs/`：`server.crt`/`server.key` 是自签 EC P-256 证书（CN=localhost，SAN 包含 `localhost` 与 `127.0.0.1`），`server.pfx` 是给 SChannel 用的 PKCS#12，口令 `prefix-dev`。**仅用于本地测试**。
- 边界：目前是自签证书 + pinning，没有做 CA 链、吊销检查、主机名校验（可以用 `--insecure` 跳过 pinning，仅用于演示）；公网部署应换成 CA 证书 + 系统信任链或更完整的校验。

```powershell
prefix_server --port 5555 --tls --cert modules\01-prefix\certs\server.pfx --cert-password prefix-dev
prefix_client --port 5555 --name alice --tls --cacert modules\01-prefix\certs\server.crt --auto
```

### 7.2 认证（PBKDF2-HMAC-SHA256）

`crypto.*` 自己实现了 SHA-256、HMAC-SHA256、PBKDF2-HMAC-SHA256、十六进制编解码、常量时间比较和基于 `std::random_device` 的安全随机 token（学习用途；生产请使用经过审计的密码学库）。

`auth.*`：

- 凭据：随机 16 字节盐 + PBKDF2-HMAC-SHA256（默认 10000 轮，测试用 1000/2000 轮）得到 32 字节哈希；
- 用户文件每行 `name:salt_hex:hash_hex:iterations`，`#` 开头为注释；
- 生成用户文件：

```powershell
prefix_lab users add users.txt alice wonderland 10000
prefix_lab users list users.txt
```

- 服务端 `--users users.txt` 开启认证；`HELLO` 必须带正确的 `password`，或带之前 `WELCOME` 发的 `token` 重连；
- 认证失败返回 `ERROR code=auth_failed`，不创建/不绑定玩家；
- 密码登录会签发新 token 并让同名的旧连接收到 `superseded`；令牌重连保持同一个玩家 `id`、`room_id`、`best_score`；
- 无 `--users` 时保持原来的开放模式（只按名字，令牌重连），方便本地测试。

注意：明文模式下 `HELLO` 里的密码是明文传输的；需要输入密码时请配合 `--tls` 使用。

### 7.3 房间列表与多房间

- 服务端启动时自动创建默认房间 `1: lobby`；玩家 `HELLO` 默认进入大厅，也可以用 `room=<id>` 或之后 `JOIN_ROOM` 进入其他房间；
- 每个 `Room` 独立维护 `round`、`round_active`、`deadline`；`START`/`SUBMIT`/`ROUND`/`ROUND_END`/排行榜都只作用于当前房间，不同房间互不干扰（各自从 `round=1` 开始）；
- `ROOMS` 返回 `ROOM_LIST`：`id:name:connected:phase;...`，其中 `connected` 是该房间当前在线人数，`phase` 为 `waiting` 或 `playing`；
- `CREATE_ROOM name=<name>`：清洗名字（字母/数字/`_`/`-`，最长 24），为空则用 `room<id>`，重名自动加 `-1`、`-2` 后缀；创建者自动加入；
- `JOIN_ROOM room=<id>`：房间不存在返回 `room_not_found`；房间在线人数达到 `--max-room-players`（默认 16）返回 `room_full`；切换房间会清空该玩家在当前房间的 `best_score`，若旧房间正在回合中则检查旧房间是否可以结束；
- `LEAVE_ROOM`：离开后 `room_id=0`，此时 `START/SUBMIT` 返回 `not_in_room`，需重新 `JOIN_ROOM`/`CREATE_ROOM`；
- 玩家掉线或心跳超时后，如果房间内剩下的在线玩家都已提交，该房间的回合会正常结束；若房间已无在线玩家，回合直接取消（`round_active=false`）；
- 客户端交互命令新增 `rooms`、`create <name>`、`join <id>`、`leave`；自动模式支持 `--room <id>`。

### 7.4 回合计时器

- 服务端 `--round-timeout <ms>`（默认 60000；设为 0 关闭计时）；`ROUND` 消息带 `timeout_ms` 告知客户端；
- `start_round_locked` 记录 `deadline = now + timeout_ms`；每个连接线程每轮循环（约 50 ms 一次）调用 `check_round_timers()`；
- 到期时对房间内**未提交的在线玩家**：写入 `SCORED valid=0 score=0 stars=0 errors=round timeout`、记入 replay（`timeout=1`）、`best_score = max(best_score, 0)`；已提交的玩家保留自己的分数；随后广播 `ROUND_END reason=timeout`（按 `best_score` 排名，例如有一方已拿 100 分则其获胜）；
- 超时后房间回到 `waiting`，可以继续开始下一回合；
- 计时器只在有连接线程在跑时被检查（当前线程模型下足够）；更严谨的实现可以用独立定时器线程或最小堆事件循环。

## 8. 运行演示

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
[server] WELCOME id=1 name=alice phase=waiting players=1 room=1 room_name=lobby round=0 token=...
[server] ROUND level=<194 chars> level_name=vlsm-101 round=1 timeout_ms=60000
[server] SCORED errors= round=1 score=100 stars=3 valid=1
[server] ROUND_END leaderboard=alice:100:3 reason=all_submitted round=1 winner=alice
```

## 9. 测试

v4 基础联机新增 8 个测试（总数 92）：

- `test_net_protocol.cpp`（6 个）：转义、消息编解码、坏 payload、大端长度帧、粘包/拆包逐字节、零长度/超大长度拒绝；
- `test_arena_server.cpp`（2 个）：真实 loopback TCP 的多人整回合流程（注册、开始、权威评分、拒绝缺子网方案、排行榜、心跳、重放、令牌重连、平局判定）以及单人回合 + 心跳超时 + 重连。

v4 打磨轮新增 12 个测试；随后中文化（i18n）新增 3 个测试，总数 **107**：

- `test_crypto_auth.cpp`（6 个）：SHA-256、HMAC-SHA256、PBKDF2-HMAC-SHA256 已知向量，hex/常量时间比较/随机数，密码凭据与验证，用户文件读写与错误行；
- `test_tls.cpp`（2 个）：真实 SChannel 回环握手 + 加密回显（含证书 pin 成功），以及错误 pin 证书被拒绝；
- `test_arena_polish.cpp`（4 个）：密码/令牌认证与冒充拒绝、房间创建/加入/满员/离开/隔离回合/重名后缀、回合计时器自动超时结算与下一回合、TLS + 认证 + 回合计分整合；
- `test_i18n.cpp`（3 个）：`--lang` 解析与参数剥离、非法语言报错、中英文库输出切换并恢复英文。

### 7.5 中文 / English 切换

- `i18n.*` 提供 `Language{English, Chinese}`、`tr("English", "中文")`、`parse_language`、`initialize_language`；
- 所有任务 01 CLI（`prefix_plan`、`prefix_sim`、`prefix_lab`、`prefix_server`、`prefix_client`）启动时扫描 `--lang zh|en` / `--lang=zh` 并把它从参数列表中移除；没有 `--lang` 时读环境变量 `PREFIX_LANG`；再没有就调用 Windows `GetUserDefaultUILanguage()`，中文系统默认中文，其他默认英文；
- 程序调用 `setup_console_utf8()` 把控制台切到 UTF-8，MSVC 编译选项加 `/utf-8`，保证中文正常显示；
- 库层（`format_stats`、`format_score`、`format_plan_tree`、`format_operations_report` 及常见校验错误）内部也使用 `tr()`，所以 `prefix_sim`/`prefix_plan` 的报告会一起中文化；测试默认语言固定为英文，避免受系统语言影响；
- 交互导览（`prefix_plan` 的 `guide`、`prefix_client` 的快速指南/关卡摘要）全部中文化。

## 10. 自测题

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
12. TLS 握手里客户端和服务器分别用 SChannel 的哪些函数？`SECBUFFER_EXTRA` 为什么在握手和 `DecryptMessage` 中都要保留？丢掉它会出现什么现象？
13. 客户端证书 pinning 比较的是什么？它防的是哪种攻击？为什么说 pinning 不等于完整的 PKI 校验？
14. PBKDF2 里的 salt 和 iterations 分别防什么？为什么数据库里不能直接存密码或普通 SHA-256？为什么验证哈希要用常量时间比较？
15. 密码登录和 token 重连有什么区别？为什么令牌重连不需要再次发送密码？如果 token 泄露了有什么风险？
16. 房间切换时为什么要重置 `best_score`？旧房间正在回合中时离开，服务端要检查什么？
17. 回合计时器到期时，已提交和未提交的玩家分别得到什么结果？为什么 `ROUND_END` 里还要带 `reason`？
18. 目前计时器检查依赖连接线程的 50 ms 循环，如果房间里所有人都没有连接线程在跑会怎样？怎样改成独立定时器线程或事件堆？

## 11. 已知边界与下一步

- TLS 目前是 TLS 1.2 + 自签证书 pinning，没有做 CA 链/吊销/主机名校验；密码哈希算法是自己实现的（学习用途），公网部署应换成经过审计的密码学库/系统证书验证，并加登录限速、输入限长等防护。
- 明文模式下密码会以明文出现在 `HELLO` 中，务必配合 `--tls` 使用；token 也只是 bearer 凭证，泄露后等同于会话被接管。
- 服务端每个连接一个阻塞线程 + 一把状态锁的简单模型，发送消息在持锁状态下完成；高并发可换成单线程 `select`/IOCP 或事件循环并做异步发送队列。
- 回合计时器由各连接线程每 50 ms 检查一次，没有独立定时器线程；更严谨的实现可用最小堆/定时器线程。
- 下一步可做：观战、排行榜持久化、房间密码/私密房间、把运营模拟结果纳入联机评分，或者启动任务 02。
