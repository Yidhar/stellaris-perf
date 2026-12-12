# bench：基准测试和压力测试

[English](README.md) | [简体中文](README.zh-CN.md)

用来测量 `stellaris_perf.dll` 各项优化的自动化性能测试。使用插件本身不需要这里的任何东西。

## 组成

| 部分 | 作用 |
|---|---|
| `stellaris_bench.dll` | 修改 DXGI 交换链虚表里 `IDXGISwapChain::Present` 的槽位，用来计帧，并在下一帧于主线程上执行命令。自己的管道是 `\\.\pipe\stellaris_bench`，命令：`status`、`pause 0/1`、`speed 0..5`、`saved_random 0/1`、`save <名字>`（往当前战役文件夹里存一个本地存档，用来比较两种设置写出的字节）、`select <舰队 id>`（对这支舰队调用 `CInGameIdler::Select`，等同于点击它：不用鼠标就能让舰队窗口打开在它上面）、`mouse <x> <y>` / `mouse off`（让引擎的鼠标位置查询返回这个客户区坐标：悬停判定、tooltip、光标和地图拾取都跟着它走，真实鼠标不动；`status` 会报告鼠标下是否有 GUI 对象）。引擎地址全部来自生成的 SDK（`sdk::fn::CInGameIdler_SetPaused/SetGameSpeed/SaveGame`、`sdk::rt::CInGameIdler_paused/speed`、`sdk::rt::CGameState_date_hours`）。它加载期间还会把引擎的控制台变量 `UseSavedRandom` 置为 1（通过注册它的那段代码找到地址），之后读取的存档会保留自己的 `random_seed` / `random_count`，同一个存档的两次运行模拟出完全相同的游戏，自动存档逐字节一致；引擎默认会在读档时用时钟重新播种，两次运行几天之内就分道扬镳。 |
| `stellaris_perf.dll` 的统计共享内存 | `Local\stellaris_perf_stats_<pid>`（`perf/include/perf_shared.hpp`），只读。内容包括当前生效的设置、`CFleetManagerView::Update` 的调用次数、缓存和节流计数，以及每日 AI 更新里最重国家、存档序列化、月初岗位分配那一遍、整个月初分别正在哪个线程上跑（`ai_heavy_*`、`save_*`、`jobs_*`、`monthly_*`，给进程外的采样分析器用）。优化 DLL 本身没有任何控制通道，设置仍然只从 `stellaris_perf.ini` 读取。 |
| `scripts/dllctl.py` | 加载或卸载两个 DLL。加载是远程 `LoadLibraryW`；卸载通过设置 DLL 自己的事件，由 DLL 摘掉钩子、等进行中的调用都结束后自行卸载，从不在外部调用 `FreeLibrary`。 |
| `scripts/bench_fm.py` | 在一次连续运行里做 A/B，不需要读档。 |
| `scripts/ab_setting.py` | 在运行中的游戏里对任意 `stellaris_perf.ini` 键做 A/B，ABBA / BAAB 分组，报告每个游戏日的墙钟毫秒和进程 CPU 毫秒，以及配对的 95% 区间。适用于只持续几十天的战斗：每组在 `game_session.py load` 之后运行一次。 |
| `scripts/game_session.py` | 自动读档：用指定存档和指定的一组 mod 启动游戏，启动 5 秒后加载插件、引擎启动完成后加载 bench DLL，暂停；`close` 关掉这局游戏并把用户的 `continue_game.json`、`dlc_load.json` 放回去。它只会关自己启动的那个游戏。 |
| `scripts/phase_ab.py` | 在一局运行中的游戏里按若干游戏日为一块交替两组设置，比较插件的阶段计时（`phase_profile`）：按日子的种类给出每个阶段的均值和差值的 95% 区间，以及模拟各阶段之和。任何 ini 键都可以，包括 `phase_extra`。 |
| `scripts/save_compare.py` | 检查某个 ini 键不改变存档的字节：在同一个暂停的游戏里分别以该键关、开各存一次（bench DLL 的 `save` 命令），逐字节比较存档里的每个条目。 |
| `scripts/stellaris_paths.py` | 找到游戏目录（Steam 库）和 Documents 目录，其他脚本都用它。 |
| `scripts/gui_check.py` | 不用真实鼠标和键盘实机检查界面缓存：读档、选中玩家最大的舰队（`select`）、把引擎的鼠标放到指定坐标（`mouse`），以校验模式和开关对比两种方式运行各项缓存。 |
| `scripts/rule_report.py` | 打印 `logs\stellaris_perf_rules.csv`（`rule_profile=1`）：按规则名（由插件写入）列出每条游戏规则在各缓存路径上的耗时。 |
| `stress_mod/gen_stress_mod.py` | 生成压力测试 mod（见下）。 |
| `tools/` | 硬件计数器（缓存未命中）采样用的 WPR 配置和报告脚本。 |
| `results/` | 每次运行的 JSON 结果（首次运行时创建，不入库）。 |

**插件的文件在哪里。** `stellaris_perf.dll` 在它被加载的那个文件夹里读取 `config\stellaris_perf.ini`、写入 `logs\`。脚本使用环境变量 `STELLARIS_PERF_DIR`（如果设置了），否则用源码检出里构建组装出的 `build\plugin\stellaris-perf`，再否则用已安装的插件 `Documents\Paradox Interactive\Stellaris\plugins\stellaris-perf`。`bench_fm.py` 把要测试的设置写进那里的 `config\stellaris_perf.ini`，`rule_report.py` 读那里的 `logs\stellaris_perf_rules.csv`。（`stellaris_bench.dll` 不是插件，它的小日志写在游戏 exe 旁边。）

为什么不用 inline hook：另一个工具可能已经用 inline hook 挂了 `Present`。两个 inline hook 叠在同一个函数上，如果按错误的顺序卸载，一方会把一条指向已卸载 DLL 的跳转写回去，游戏就会崩溃。改虚表槽位和 inline hook 互不干扰。

## 用法

先编译两个 DLL（见主 README），然后在游戏运行并已读档时（脚本自己会加载 DLL；用启动器启动并启用了插件的游戏里已经有 `stellaris_perf.dll`，`dllctl.py` 会识别出来）：

```powershell
python bench\scripts\dllctl.py load all      # 在游戏中加载 perf 和 bench
python bench\scripts\bench_fm.py             # 默认 4 个 ABBA 组，每段 60 天
python bench\scripts\dllctl.py unload all
```

`bench_fm.py` 的流程：

- 修改插件文件夹里的 `config\stellaris_perf.ini`，等统计里出现新设置；
- 先让 `settle` 天过去，再计时 `days` 天；
- 按 ABBA 顺序排段，游戏逐渐变慢这类稳定漂移会在配对差里抵消；
- 事件弹窗暂停游戏时自动取消暂停，天与天之间超过 2 秒的间隔不计入；
- 舰队管理器被弹窗隐藏时（每帧更新次数低于 0.9），先暂停游戏并提示重新打开窗口，窗口恢复后重测这一段。

输出每个配置的均值、标准差和帧率，以及按 ABBA 组计算的配对差（均值和 95% 置信区间）。

自定义配置：

```powershell
python bench_fm.py --config base:fleet_manager_cache=0 --config fix:fleet_manager_cache=1 --blocks 6 --days 60
python bench_fm.py --no-fm-check --config off:opinion_cache=0 --config on:opinion_cache=1
```

## 自动读档（`scripts/game_session.py`）

```powershell
python bench\scripts\game_session.py load b46_2350 --mods none        # 改写 continue_game.json，设置这次启动的 mod（none、一个列着 mod
                                                                      # 描述文件的文本、或直接给列表），用 --continuelastsave 启动，
                                                                      # 加载 DLL，等读档完成，暂停
python bench\scripts\game_session.py close                            # 关掉这局游戏，恢复 continue_game.json 和 dlc_load.json
python bench\scripts\phase_ab.py 24 10 out.json --a trigger_eval=0 --b trigger_eval=1   # 24 块、每块 10 个游戏日，A B B A ...
python bench\scripts\bench_fm.py --reload arena_base --warmup 5 --blocks 10 --days 3 --settle 1 --config ... --config ...
```

- `--continuelastsave` 要写两个连字符：引擎检查的选项名是 `-continuelastsave`，命令行解析会去掉一个前导 `-`。它读取 `continue_game.json` 里的 `title`，设置 `g_QuickStartSave` 和 `g_bQuickStart`。
- `--reload` 让每个 ABBA 组都从同一个存档时刻开始，组间交替使用 ABBA / BAAB 顺序。读档后前几十天的漂移是非线性的，所以结果除了普通配对差，还会给出"消除顺序效应"的估计。

## 压力测试 mod

`stress_mod/gen_stress_mod.py` 会写出一个 mod（"zz perf stress"），在原版内容上复现大型 mod 里出现的负载形态，不改变游戏玩法（修正器极小，触发器永远不匹配，游戏规则保持原版结果）：

- 舰船、星球、国家修正器风暴（每次变化都重建修正器，分别测批量和不批量）；
- 舰队进入星系事件的扇出、大量全局 flag、更重的游戏规则、触发式好感度修正、mean_time_to_happen 事件；
- 竞技场：在一个星系里持续进行的超大规模舰队战，带战斗日循环、每次命中事件和舰船被毁事件；
- 额外的 AI 人口，配有岗位，同时保留一些失业和空缺，让人口迁移持续运转；
- 大量使用事件目标的触发器（几百个全局目标、动态的 `name@this` 目标、每艘船的局部目标）。

```powershell
python bench\stress_mod\gen_stress_mod.py                       # 写出 mod 文件夹并注册 mod\zz_perf_stress.mod
python bench\stress_mod\gen_stress_mod.py --enable              # 加入 dlc_load.json（会保留备份）
python bench\stress_mod\gen_stress_mod.py --disable             # 再移除
python bench\stress_mod\gen_stress_mod.py --help                # 所有规模参数
```

用完记得运行 `--disable`：启用这个 mod 时游戏比正常慢得多。不假设这台机器的任何路径：游戏目录从 Steam 库里找（注册表和 `libraryfolders.vdf`），`Documents` 取自系统（`scripts/stellaris_paths.py`）。游戏在别处时设置 `STELLARIS_DIR`，要用别的插件文件夹设置 `STELLARIS_PERF_DIR`，`xperf.exe` 不在 `PATH` 也不在 Windows Kit 里时给 `tools/pmc_report.py` 设置 `XPERF`。

用来测量的场景在测量期间必须保持不变。默认参数下竞技场的战斗时强时弱（每 10 天补一次舰队，约 100 天后玩家一方的重生次数用完），小于战况波动的效果全被淹没。要一个持续稳定的场景：

```powershell
python bench\stress_mod\gen_stress_mod.py --ai_pop_mult 3 --arena_period 2 --arena_player_refill_every 1 --arena_player_respawn_max 1000000
python bench\scripts\game_session.py load <一个晚期存档> --mods mod/zz_perf_stress.mod
```

跑大约 120 个游戏日（竞技场在下个月 1 号建立，再过两个月才稳定），然后用 bench DLL 的 `save <名字>` 命令存档，之后的测量都读这个存档。在巨型银河的 2350 年存档上，这样得到每个游戏日 600~700 ms（不带 mod 是 270），一场约 2000 条船的战斗，AI 人口三倍，脚本触发器占主线程四分之一。


## 已知限制

- 舰队管理器由 `--reload` 自动按 F9 打开。不读档时，窗口需要手动打开一次；被事件弹窗隐藏后，也需要手动重新打开，脚本会等待。
- 测的是真实时间，游戏窗口要保持在前台、不能最小化；最小化时不渲染帧，命令会超时。
