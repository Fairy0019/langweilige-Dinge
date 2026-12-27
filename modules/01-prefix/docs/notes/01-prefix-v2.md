# 板块一 v2 复习笔记：规划接入运营 + 概率模型与统计评估

对应代码：`traffic.*`、`stats.*`、`scenario.*`、`simulator.*`、`level.*`、`operations.*`、`src/lab_main.cpp`。v2 做了三件事：

1. **运营模式**：v1 的地址分配不再停在打分，而是能自动生成主机、链路、路由表和流量，跑 v0 模拟器，再和规划分合成总分。
2. **概率模型**：新增 Zipf 目的分布、均匀目的分布、显式 flow 抽样、两状态连续时间马尔可夫调制泊松过程（MMPP）。
3. **统计评估**：正态分位数、均值置信区间、Wilson 比例区间、卡方拟合优度检验，以及对比实验 CLI `prefix_lab`。

## 1. 流量模型

`TrafficProfile` 现在支持三种目的分布和两种到达模型，外加一个可选 flow 矩阵：

- **Weighted**（v0 默认）：`dest <host> <weight>` 的显式权重。
- **Uniform**：所有目的等概率。
- **Zipf**：按 `dest` 声明的顺序排名（第 1 个 rank=1），权重 `w_r = 1 / r^s`，再做归一化。`s` 越大越集中在头部；`s = 0` 退化为均匀。场景文件写法：`dest_model zipf 1.2`。
- **flows**：`flow <src> <dst> <weight>` 直接描述源-目的对，按权重抽样。存在 flows 时忽略 source/dest 权重（生成器优先使用 flow 分布）。

### 1.1 MMPP（两状态连续时间马尔可夫调制泊松过程）

- 状态在 `low` 和 `high` 之间按连续时间马尔可夫链切换，转移速率 `q_low_to_high`、`q_high_to_low`（单位：次/秒）。
- 处于某状态时，到达服从该状态速率的泊松过程（间隔服从指数分布）。
- 平稳分布：

```text
pi_high = q_low_to_high / (q_low_to_high + q_high_to_low)
pi_low  = 1 - pi_high
长期平均到达率 = pi_low * low_rate + pi_high * high_rate
```

实现 `TrafficGenerator::next_interval_seconds`：

1. 在当前状态下抽一个到达间隔 `arrival ~ Exp(rate_state)`。
2. 如果 `arrival < 距下次状态切换的时间`，扣掉这段时间并返回累计间隔。
3. 否则先推进到切换时刻、翻转状态、重抽下一次切换时间；因为指数分布无记忆性，到达间隔可在新状态下重新抽样，然后继续循环。

测试 `mmpp_long_run_rate_matches_stationary_average` 用 20 万个间隔验证：`low=100, high=1000, q_lh=2, q_hl=8` 时理论平均速率 `0.8*100 + 0.2*1000 = 280 pps`，模拟平均速率在 280 附近。也可以用 `prefix_lab mmpp 100 1000 2 8 200000 99` 亲自对比。

`scenarios/zipf-burst.net` 用 `arrivals mmpp 800 2500 2 8 low` + `dest_model zipf 1.2`：平稳高状态占比 0.2，理论平均速率 `0.8*800 + 0.2*2500 = 1140 pps`。平均负载不到 10 Mbps，但高状态瞬时 2500 pps 会打满瓶颈队列，所以丢包率明显高于同平均速率的泊松流——这就是“突发性”的威力。

## 2. 统计评估

### 2.1 正态分位数与均值置信区间

`normal_quantile(p)` 用 Acklam 有理逼近计算标准正态逆 CDF（精度约 1e-9）。

对 n 个样本，均值置信水平 `1 - alpha` 的正态近似区间：

```text
x_bar +/- z_{1-alpha/2} * s / sqrt(n)
```

其中 `s` 是样本标准差（分母 n-1），`z_{0.975} ≈ 1.959964`。大样本下由中心极限定理保证近似；`n < 2` 时半宽为 0。

**正确解读**：重复做很多次实验，每次算一个区间，约 95% 的区间会覆盖真实均值；不是“真实均值有 95% 概率落在这个特定区间里”。

### 2.2 Wilson 比例区间

送达率是二项比例 `p_hat = k / n`。Wald 区间 `p_hat ± z*sqrt(p_hat(1-p_hat)/n)` 在 `p_hat = 1` 或接近 0 时会退化（宽度为 0），所以用 Wilson score 区间：

```text
denom = 1 + z^2 / n
center = (p_hat + z^2 / (2n)) / denom
margin = z * sqrt(p_hat(1-p_hat)/n + z^2 / (4n^2)) / denom
CI = [center - margin, center + margin]  （截断到 [0, 1]）
```

例：50/100 的 95% Wilson 区间约为 `[0.4038, 0.5962]`；200/200 的 95% 区间约为 `[0.9812, 1.0]`，而不是 `[1, 1]`。

`prefix_sim` 现在会直接打印：

```text
Latency CI : 95% CI for mean = [10.237, 10.479] ms (n=1990)
Delivery CI: 95% Wilson CI = [99.082%, 99.728%]
```

### 2.3 卡方拟合优度检验

把样本分到 k 个桶，观察频数 `O_i`，期望 `E_i = N/k`：

```text
chi2 = sum_i (O_i - E_i)^2 / E_i,  df = k - 1
```

p 值 = `P(X >= chi2)`，X 服从自由度 df 的卡方分布，用正则化上不完全伽马函数 `Q(df/2, chi2/2)` 计算（`chi_square_p_value`）。`p >= 0.05` 时在 5% 显著性水平下不拒绝“均匀”假设——注意是“没有证据说明不均匀”，不是“证明了均匀”。

`prefix_lab chi-square 10 10000 42` 对 `mt19937_64` 做均匀性检验（10 个桶、9 个自由度）。

## 3. 运营模式：从规划到模拟

关卡文件新增可选的 operations 段：

```text
router r1
router r2
routerlink r1 r2 10 5 16          # 路由器间链路：带宽 Mbps、时延 ms、队列容量
attach hq r1 100 1 32             # 子网挂到路由器：访问链路
flow hq branch-b 3                # 源子网 -> 目的子网，权重
rate 1200                         # 泊松到达率（MMPP 用 arrivals mmpp ...）
size 64 1500
target_p95 20                     # 运营评分的目标 p95 时延（ms）
packets 1000                      # 默认发包数
seed 42                           # 默认种子
```

`build_operations_scenario(level, allocations)` 做四件事：

1. **主机**：每个子网生成一个代表主机，节点名就是子网名，IP 取分配前缀内的第一个可用地址：
   - `/0../30`：`network + 1`；
   - `/31`：`network`（RFC 3021 两个地址都可用）；
   - `/32`：`network`（地址本身）。
2. **拓扑**：加入所有路由器、routerlink、attach 访问链路；主机唯一相邻路由器自动成为它的默认网关。
3. **路由表（Dijkstra）**：对每个路由器 `s` 在路由器图上跑 Dijkstra，边权是链路时延，距离相同时比跳数、再比节点编号。`first_hop[target]` 记录从 `s` 到 `target` 的第一跳。
   - 目的子网挂在本地路由器：下一跳直接是目的主机；
   - 否则下一跳是 `first_hop[attachment_router]` 对应的邻居路由器；
   - 路由前缀就是 v1 分配到的 CIDR，所以一条路由覆盖整个子网，真正用到了 LPM 和前缀聚合。
4. **流量**：把 `flow` 转成 `TrafficFlow`（主机节点 id + 权重），到达模型、包大小、目标时延等一并写入 `Scenario`。

### 3.1 综合评分

```text
operations_score = 100 * delivery_rate * min(1, target_p95 / p95)
total_score      = 0.4 * planning_score + 0.6 * operations_score
```

- 送达率来自模拟；`p95` 是送达包的 95 分位时延（没有送达包时运营分为 0）。
- 星级：
  - 3 星：规划 3 星且总分 >= 90；
  - 2 星：规划至少 2 星且总分 >= 70；
  - 否则 1 星。

例子：送达率 90%、p95 = 40 ms、目标 20 ms，则运营分 = `100 * 0.9 * 0.5 = 45`；若规划分 80，总分 = `0.4*80 + 0.6*45 = 59`，只能拿 1 星。

`levels/branch-office.net` 的自动求解结果（最优规划 + 1000 包）：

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

交互模式下 `submit` 会先检查规划、打印前缀树和规划分；如果关卡带 operations 段，再自动跑运营模拟并打印总评。`run` 可以单独重跑运营模拟；`--packets`、`--seed`、`--rate` 可以覆盖关卡默认值。

## 4. 新增工具

```powershell
# 规划 + 运营完整关卡
modules\01-prefix\build\Release\prefix_plan.exe modules\01-prefix\levels\branch-office.net --auto

# Zipf + MMPP 流量模拟
modules\01-prefix\build\Release\prefix_sim.exe modules\01-prefix\scenarios\zipf-burst.net --packets 3000 --seed 42

# 概率实验
modules\01-prefix\build\Release\prefix_lab.exe mmpp 100 1000 2 8 200000 99
modules\01-prefix\build\Release\prefix_lab.exe chi-square 10 10000 42
modules\01-prefix\build\Release\prefix_lab.exe zipf 1.0 4 100000 7
```

## 5. 自测题

1. Zipf 指数 `s` 增大时，流量更集中还是更均匀？`s = 0` 是什么分布？rank 1 和 rank 2 的权重比是多少？
2. 两状态 MMPP 的平稳高状态占比怎么推导？若 `low=800, high=2500, q_lh=2, q_hl=8`，平稳高状态占比和长期平均到达率分别是多少？
3. 为什么状态切换时可以直接重新抽到达间隔？这用到了指数分布的什么性质？
4. 均值 95% 置信区间 `[10.237, 10.479]` 的正确解释是什么？为什么样本量变成 4 倍后半宽大约减半？
5. 200 次送达 200 次，Wald 区间是多少？Wilson 区间是多少？为什么说 Wald 在这个场景下退化？
6. 10 个桶的卡方检验自由度是多少？`p = 0.60` 说明什么、不说明什么？
7. 运营路由中，`r1` 到挂在 `r3` 上的子网，为什么下一跳是 `first_hop[r3]` 而不是 `r3` 本身？什么情况下两者相同？
8. 某方案送达率 80%、p95 = 50 ms、目标 p95 = 20 ms、规划分 90，运营分、总分和各星级条件分别是什么？
9. 把 `/31` 子网的代表主机 IP 取成 `network + 1` 可以吗？`/32` 呢？

## 6. 下一步（v3）

- 进阶协议机制：NAT / ACL 防火墙、DNS 域名树、VLAN / STP、RIP / OSPF、IPv6 前缀树、CDN 缓存（LRU + 命中率）。
- 更多关卡与种子关卡列表；图形界面。
- 联机（v4）：socket、协议帧、权威服务端、断线重连。
