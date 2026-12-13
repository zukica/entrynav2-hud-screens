# EntryEvo CarPlay Guidance（MINI F54 原厂 HUD 导航投射）

> **重要限制：本项目目前仅支持原厂抬头显示（HUD，MOST `0x82/0x00`），不可在仪表（6WB 液晶仪表 / `0x82/0x02` / FPK）上运行。**
> 代码层已明确拒绝向 `0x82/0x02` 仪表通道发送数据；请勿在无原厂 HUD 的车辆上部署。

> **非商业许可声明**：本项目为个人学习、技术研究与自车非商业使用工程，参考了多个 PolyForm Noncommercial 1.0.0 开源项目（详见文末与 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)），**严禁用于任何商业用途**。

将 iPhone CarPlay 实时导航引导（**原厂风路口略缩图、环岛与多岔路拓扑、左侧胶囊接近倒数条、距离/单位、将要驶入的中英文路名、多车道指引箭头、白天绿/夜间橙自动切换**）实时投射到 **MINI F54（EntryNav2 / EntryEvo）** 原厂光学抬头显示（MOST FBlock `0x82` / Inst `0x00` `HUDTerminal`）。

---

## 一、核心功能与原厂还原细节

- **原厂三层矢量路口略缩图**：基于 CarPlay `0x5202` 下发的 `JunctionType`、`JunctionElementAngles[]` 与 `ExitAngle`，按三层叠画法绘制原厂风格道路切片——外圈原厂高亮色镶边、内部深灰路面、中心粗白实心行驶箭头，支持普通转弯、多岔路口及环岛。
- **白天绿 / 夜间橙硬件自动切换**：道路外边框直接调用 MINI F54 HUD 原生硬件调色板索引 `5`，白天自动呈现原厂黄绿色，夜间随全车仪表灯光自动切换为琥珀橙色，无需软件手动判断昼夜。
- **原厂竖直胶囊接近倒数条**：进入路口前 500 m（或当前路段更短时按实际路段长度）时，在画面左侧显示细灰圆角胶囊外框与顶部对齐的亮白实心倒数柱，随剩余距离平滑缩减。
- **底部多车道指引共存**：实时解析 `0x5204` 车道信息；有车道指引时上方自动紧凑排布胶囊倒数条与路口略缩图，下方全宽显示多车道组合箭头（推荐车道亮白、非推荐车道暗灰），无车道信息时自动恢复大尺寸路口布局。
- **将要驶入路名优先与异常容错**：优先显示 `AfterManeuverRoadName`（将要驶入道路名称），缺失时回退当前路名；增量合并 `0x5201` 状态以保留长直路及快速路出口的车道信息；遇到 CarPlay 施工/事故等路况弹窗时保持引导缓存（25 秒防抖保护），不中断 HUD 显示。

---

## 二、核心原理与系统架构

本项目采用 **Hook 采集 + 独立守护进程渲染** 的两段式解耦架构，避免阻塞原厂 `CARPLAY` 主进程：

### 1. iAP2 协议注入与会话安全捕获（`libentryevo_guidance.so`）
- **无损符号拦截**：通过 `LD_PRELOAD` 拦截原厂 `CARPLAY` 进程中的 `CinemoCreateIAP`、`NmeIAP2Message::Encode` 与 `NmeIAP2Message::Decode`。
- **严格声明重建与原生订阅**：在 `0x1D01 (IdentificationInformation)` 中严格校验并补齐 `0x001E`（RouteGuidanceDisplayComponent）及 `0x0006` / `0x0007` 声明；收到 `0x1D02` 后由独立可 `join` 后台线程按会话代际租约调用车机原生 `StartRouteGuidanceUpdates`，杜绝重连后的陈旧指针风险。
- **非阻塞本地转发**：解析 `0x5201` / `0x5202` / `0x5204` 后编码为容量受限、UTF-8 安全的紧凑数据报，通过本地 UDP 异步发送给渲染守护进程。

### 2. 原生 MOST Packetizer 矢量渲染（`entryevo-guidance-forwarder`）
- **运行时动态加载原厂库**：通过 `dlopen` 加载车机自带的 `libvmostclient.so`，无需在仓库中存放或静态链接任何车机闭源库。
- **实车验证的 Packetizer 通道**：采用 `channel = 2`（MOST Packetizer）+ `op = 6`（`StartResultAck`）+ `vmostMostPacketizerFlush(0x0101, 0x82, 0x00, 0x0300, 0)` 及 `0xF1/0x06` 状态维护，向 `0x82/0x00` `HUDTerminal`（`120×72` 画布，handles `1..6`）推送 UTF-16BE 文本与 `0x021D` 矢量多边形。
- **双缓冲与原厂导航优先**：通过 `SwitchVisibility (0x020E)` 在缓冲 `5`/`6` 之间无闪烁切换；检测到原厂导航活跃时自动让权，导航结束或 CarPlay 断连时自动清屏，不残留箭头。

```text
┌──────────────────────┐    iAP2 (0x1D01/0x1D02/0x5200..0x5204)    ┌──────────────────────────────────┐
│    iPhone CarPlay    │ ────────────────────────────────────────► │ /opt/app/usr/MediaPlayer/bin/    │
│ (Apple 地图 / 高德等) │ ◄──────────────────────────────────────── │ CARPLAY + libentryevo_guidance.so│
└──────────────────────┘      0x1D01 注入 0x001E + StartRGD        └────────────────┬─────────────────┘
                                                                                    │
                                            会话代际安全封装                         │ 本地 UDP (非阻塞)
                                            (转向/路名/路口拓扑/车道)                ▼
┌──────────────────────┐    MOST 0x82/0x00 Packetizer (ch=2,op=6)  ┌──────────────────────────────────┐
│  原厂光学 HUD (82/00) │ ◄──────────────────────────────────────── │   entryevo-guidance-forwarder    │
│   ❌ 禁用 82/02 仪表   │   libvmostclient + PacketizerFlush       │ (状态机 + 矢量路口/胶囊/车道渲染)  │
└──────────────────────┘                                           └──────────────────────────────────┘
```

---

## 三、工程结构

```text
entryevo-carplay-guidance/
├── Makefile                                # 宿主机单元测试 + Zig ARMv7 交叉编译 + ELF/GLIBC 门禁
├── README.md                               # 项目说明（本文件）
├── THIRD_PARTY_NOTICES.md                  # 上游参考项目版权与许可声明
├── abi/                                    # ARM32 Cinemo ABI 与 iAP2 帧结构参考模型
├── src/
│   ├── carplay_preload.cpp                 # LD_PRELOAD 入口（CinemoCreateIAP / Encode / Decode Hook）
│   ├── carplay_hook_bridge.*               # 回调桥接与异常隔离
│   ├── native_session_manager.*            # 全局单调会话代际、对象租约与延迟释放
│   ├── native_subscription_pump.*          # 后台可 join 订阅重试泵
│   ├── identify_rgd_builder.*              # 严格 0x1D01 Group 30 声明重建（fail-closed）
│   ├── rgd_guidance_adapter.*              # iAP2 0x5201 / 0x5202 / 0x5204 解析与状态缓存
│   ├── guidance_datagram.*                 # 容量受限、UTF-8 安全的本地数据报编解码
│   ├── entryevo_guidance_forwarder.cpp     # 独立 MOST HUD 渲染守护进程
│   ├── entryevo_vmost.*                    # libvmostclient 动态加载与 PacketizerFlush 封装
│   ├── f54_most.*                          # 0x82/0x00 HUDTerminal 编码、三层路口/胶囊条/车道矢量绘制
│   ├── f54_most_controller.*               # 帧去重、双缓冲切换、原厂导航退让与清屏状态机
│   └── f54_most_probe.cpp                  # 独立 HUD 探测与点亮诊断工具
├── tests/                                  # 主机端 C++ / Python 单元测试套件
├── tools/                                  # 车机只读调研、ELF/GLIBC 检查与离线分析脚本
└── dist/entryevo-guidance-persist/         # 预编译 ARMv7 二进制与无损常驻安装/卸载脚本
```

---

## 四、已验证平台与兼容性

| 项目 | 实车验证规格 |
| :--- | :--- |
| **车辆 / 主机** | 2022 MINI F54 · EntryNav2（EntryEvo，Linux ARMv7，无线 CarPlay） |
| **系统 / ABI** | `arm-linux-gnueabihf`，目标兼容 `GLIBC_2.4`（车机实测 `libc-2.15.so`） |
| **支持显示终端** | ✅ **仅支持原厂抬头显示 HUD（MOST `0x82/0x00`，`120×72` 画布）** |
| **仪表支持情况** | ❌ **不支持 6WB 液晶仪表 / `0x82/0x02` / FPK，不可在仪表上运行** |
| **导航 App** | Apple 地图（全功能含 `0x5204` 车道、路口拓扑与接近倒数）；其他支持 CarPlay RGD 的地图 App 视其下发字段而定 |

---

## 五、本地测试与交叉编译

### 运行宿主机单元测试
```bash
make build/rgd_f54_end_to_end_test build/guidance_candidate_test build/f54_most_test build/f54_most_controller_test build/f54_most_sink_test
./build/rgd_f54_end_to_end_test && ./build/guidance_candidate_test && ./build/f54_most_test && ./build/f54_most_controller_test && ./build/f54_most_sink_test
```

### 交叉编译 ARMv7 车机产物
需准备 `zig`（实测 `0.17.1`）以及 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) 中列出的 `reference/EntryNav2-CarPlay-Cluster/rgd/iap2_rgd.c` 解析器依赖：
```bash
make build/target/libentryevo_guidance.so build/target/entryevo-guidance-forwarder build/target/f54-most-probe
```
构建流程会自动运行 `tools/inspect_elf.py` 校验 `ELF32 ARM` 格式与 `GLIBC <= 2.15` 符号版本门禁。

---

## 六、无损常驻部署（不修改只读根分区）

预编译产物与脚本位于 [`dist/entryevo-guidance-persist/`](dist/entryevo-guidance-persist/)。
常驻机制复用车机原厂可写分区 `/opt/app/cisu` 与 `aufs_mount.sh` 的 `UpdateLayer1` 叠层，**无需将系统根分区 `/` 挂载为读写（`rw`）**，最大限度降低变砖风险。

> **安全提示**：操作前请保持车辆静止并开启点火（ACC/ON），切勿在行驶中操作终端。

### 1. 上传并安装（macOS / Linux 终端）
```bash
cd dist
ssh root@169.254.1.0 "mkdir -p /tmp/entryevo-guidance-persist"
scp entryevo-guidance-persist/* root@169.254.1.0:/tmp/entryevo-guidance-persist/
ssh root@169.254.1.0 "sh /tmp/entryevo-guidance-persist/install-persist.sh"
```
*(说明：先 `mkdir -p` 再复制文件可避免 macOS 新版 OpenSSH `scp -r` 的 SFTP `realpath` 报错。)*

### 2. 重启车机生效
长按音量旋钮约 25–30 秒重启主机（或锁车休眠后重新上电），即可自动生效。

### 3. 查看状态 / 临时禁用 / 一键卸载回滚
- **查看运行状态**：
  ```bash
  ssh root@169.254.1.0 "sh /opt/app/cisu/entryevo-guidance/status-persist.sh"
  ```
- **临时禁用（保留文件，下次重启按原厂启动）**：
  ```bash
  ssh root@169.254.1.0 "touch /opt/app/cisu/entryevo-guidance/disabled && sync"
  ```
- **一键完全卸载恢复原厂**：
  ```bash
  ssh root@169.254.1.0 "sh /opt/app/cisu/entryevo-guidance/uninstall-persist.sh"
  ```

---

## 七、致谢与非商业开源许可

本项目在协议分析、iAP2 RGD 解析与 MOST HUDTerminal 交互上参考并致谢以下开源项目（详细版权与 Required Notice 见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)）：

- [nivanikov/EntryNav2-CarPlay-Cluster](https://github.com/nivanikov/EntryNav2-CarPlay-Cluster)（EntryNav2 CarPlay RGD 获取与 `iap2_rgd.c` 解析器参考）
- [Jiraiya43/EntryNav2-Android-Auto](https://github.com/Jiraiya43/EntryNav2-Android-Auto)（EntryNav2 `vmost` 传输与 F 系 MOST 模型参考）
- [st1ng/nbtevo-carplay-advanced](https://github.com/st1ng/nbtevo-carplay-advanced)（MINI F54 MOST `HUDTerminal` 协议、调色板索引与布局参考）

上述参考项目及本项目均遵循 **PolyForm Noncommercial License 1.0.0**：
- **允许**：个人学习、技术研究、代码审阅、自车非商业使用与非商业二次开发（须保留完整版权与 Required Notice）。
- **严禁商用**：禁止任何个人或商业机构将本项目源码、脚本或编译产物用于收费刷机/安装、硬件或软件盒子打包售卖等任何商业用途。
