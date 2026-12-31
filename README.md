# HAM Toolbox for ESP-Mosaico

面向业余无线电爱好者的 ESP-Mosaico（ESP32-S31）触屏工具箱。应用使用 480×480 CO5300 触摸屏、Wi‑Fi、ES8311 麦克风/扬声器、右侧交互模块（双机械键与 LDR）和可选摄像头，支持在线编译、GSP 原生模拟器预览以及通过 Vibe Mode 安装。

## 已实现功能

首页显示本地时间、日期、中文天气和观测位置；顶部右侧用手机式 Wi‑Fi 图标替代在线文字胶囊，原先的 `ESP-MOSAICO` 位置显示当前城市（如“哈尔滨”），不再显示“位置 · 配置”胶囊。主菜单和每个工具均为独立页面：

| 页面 | 功能 |
| --- | --- |
| 电磁环境 | 第 1 页显示太阳黑子数、F10.7、地磁 Kp/A、太阳风以及 D 层/F 层对短波传播的影响，每 30 分钟从 HamQSL 自动刷新；第 2、3 页以 2×3 卡片显示 6 个常用短波波段，按优/良/差分色，点击进入详情显示范围、用途、当前状态、太阳高度与 24 小时传播色带。 |
| 设置 | 哈尔滨/北京/上海/广州快捷位置、经纬度/海拔/时区步进修改、音量、CW 音调和 WPM；写入 NVS。 |
| CW 收发 | ASCII/数字/常用标点摩尔斯编码；点击输入框打开 480×480 九宫格键盘（字母/数字切换、连按换字母）；重置清空、确认与呼号常用模板；交互模块左键输入点、右键输入划；扬声器自动键发报、麦克风 Goertzel 音调解码与自适应 WPM。 |
| 卫星跟踪 | 仅保留支持业余通信、SSTV/SSDV、APRS/分组转发和数字慢扫等用途的 53 颗在轨卫星，内置快照每日按白名单更新轨道参数；按名称或 NORAD 编号检索并加入最多 32 颗关注列表。AMSAT-UK/ARISS 发布 ISS SSTV 通告后，从通告时间起自动加入关注并在发送结束后自动移出，手动关注不会被覆盖。默认 3D 轨道页优先绘制关注卫星并高亮当前卫星；中央区域下滑进入关注列表，按到达头顶的时间排序；点击卫星进入方位、仰角、三次过境与频率详情页。 |
| SSTV 收发 | 默认 Robot36、320×240 RGB565、8 kHz；接收时同步把原始音频保存为 NAND WAV，可用“重解录音”重新解码修正；可调用 ESP-Mosaico 摄像头取图并预览，扬声器发射摄像头/接收图或内置测试图案。 |
| FMO 监控 | 兼容 54dashayu/esp32-fmo-companion 的 WebSocket 协议；支持登记最多 4 台 FMO 主机（`.local` 域名仅保存前缀，连接时自动补回 `.local`），可切换主备；每台连接 `/events` 与 `/ws`，只有主设备驱动主页、弹窗和语音。FMO 服务器页底部或服务器切换弹窗的“FMO 设备”入口可分别编辑各设备并点“设为主”切换主备。主页显示居中大呼号、未通联黄色空心 `☆` / 已通联黄色实心 `★ + 次数`、远端地址、左侧罗盘与紧贴罗盘的单行大字号“方位°  距离 km”和当前服务器卡片；服务器选择层提供“收藏 / 活跃 / 全部”标签。通话中呼号颜色由 AI Passport `P-`/`P.` 前缀（蓝色）、语音消息头 `vendor`（硬件橙色、软件白色）以及无 `vendor` 时的 Maidenhead 网格回退规则动态判定，停止通联后待机呼号变灰，不写死呼号；本机呼号从 `user/getInfo` 获取并自动过滤。呼入弹出层保留，新呼号立即替换，呼叫停止或点击弹窗后收起；480×480 带省界的中国地图铺满作为背景，呼号、大字号通联次数、设备类型、手台、天线与地址作为透明前景叠加，两个位置标记与连线位于信息区下方的清晰区域并保持居中；手台型号（白色）与天线/QTH（青色）取自 APRS BEACON，仅在有值时显示且不带字段前缀，缺失时不显示占位或本机配置。呼入位置优先使用 APRS BEACON 坐标，其次事件 GPS，最后 Maidenhead 网格；已移除主页“报文”按钮和原始报文窗口。主设备连接 `/audio`（8 kHz PCM16 单声道），开机默认静音；双击呼号切换静音/发声，FMO 页左侧纵向滑动调节 0–100% 音量，静音时不打开扬声器。通联日志保存在 NAND，开机同步近三天、每 120 秒检查增量，并提供手动全量同步；按规范化呼号 + UTC 日期去重，`P-`/`P.` 去前缀后参与显示、匹配与本地通联次数统计。 |

页面通过板载 BMI270 的重力方向保持朝上，并用陀螺仪抑制移动过程中的误切换，支持 0/90/180/270 度自动旋转和触摸方向同步；关闭了左右倾斜/甩动翻页。主菜单采用可上下滚动的两列大卡片，包含“电磁环境、设置、卫星、SSTV、FMO、CW 收发、关于”七个入口，去掉了广播、标题说明、返回按钮、底部描述和主页/菜单 dock；关于页集中列出 ESP-IDF、ESP-GSP、ESP-Mosaico BSP/Utils、esp32-fmo-companion、FmoLogs、Noto CJK、cJSON 与 QOI 仓库地址并致谢。首页去除 IP 文字，时间放大并水平居中，天气卡片扩展到安全区底部；点击天气卡片进入详情页，左滑返回首页。界面按 Mosaico 480×480 圆角 AMOLED 可见区域和 BSP 示例的 28 px 安全边距布置内容。首页左滑进入菜单，菜单右滑回首页；进入子功能后，从左向右滑动返回菜单。屏幕左侧纵向滑动调整音量，右侧纵向滑动调整亮度，默认亮度由交互模块 LDR 光感自动映射；FMO/卫星子页面中央纵向滑动用于翻页，主菜单纵向滑动用于滚动入口。

## 每日星历

轨道参数来源为 CelesTrak active 目录：
<https://celestrak.org/NORAD/elements/gp.php?GROUP=active&FORMAT=csv>

设备不再保存全量 17,000 余颗活跃对象。`components/app_core/data/amateur_satellites.txt` 以 AMSAT 当前 FM、线性转发器、分组转发/APRS、SSTV/SSDV 清单为来源维护 53 颗在轨业余与图像卫星白名单；固件内置 2026-12-29 UTC 轨道快照，约 3.4 KiB。设备联网并完成 NTP 校时后，每个 UTC 日首次检查仍下载 active CSV 获取最新 GP 数据，但只把白名单内且成功解析的对象写入紧凑的 HSAT v2 文件：

~~~text
/nand/ham_toolbox/satellites.bin
~~~

HSAT v2 会拒绝升级前遗留的全量 HSAT v1 文件，因此首次刷入新版后会立即使用内置业余目录。文件写入采用临时文件替换，完成后调用 mosaico_nand_storage_reclaim()；最近一次成功目录写入 NVS 并在重启后优先加载。断网或下载失败时继续使用最近成功文件或固件内置快照。GP 数据只用于简化 J2/开普勒过境规划，不作为精密定轨产品。

设备每 6 小时依次读取 AMSAT-UK SSTV 搜索 RSS（`https://amsat-uk.org/feed/?s=SSTV`）、ARISS RSS（`https://ariss-usa.org/feed/?s=SSTV`）及 ARISS 固定 IP 后备连接，从事件公告的 `pubDate` 与正文中的 UTC 结束时间建立 `[通告时间, 发送结束)` 活动窗口。失败后 30 分钟再试，成功事件持久缓存到 NVS。窗口内 ISS 会作为临时关注卫星显示在设备与 Web 关注列表；结束后自动移出，且不会写入或删除用户的手动关注列表。Web 端用“SSTV 自动”标记临时关注项。

## FMO 监控协议

参考实现：<https://github.com/54dashayu/esp32-fmo-companion>

在“FMO 服务器 → FMO 设备”（或服务器切换弹窗中的“FMO 设备”）进入设备页，可分别编辑最多 4 台设备的 IP 或域名，点右侧“主设备/设为主”切换主备；局域网配置页仍支持逗号/分号/空格分隔的多台主机（可带端口，可粘贴 http/https/ws URL）。以 `.local` 结尾的 mDNS 名称仅登记前缀（例如 `fmo1.local` 保存为 `fmo1`），连接时自动补回 `.local`。应用为每台设备连接：

~~~text
ws://<host>/events
ws://<host>/ws
ws://<primary>/audio
~~~

解析 qso/callsign、station/getCurrentResponse、station/getListResponse、station/getPinnedListResponse、station/getActiveListResponse、station/setCurrentResponse、config/getUserPhyDeviceNameResponse、config/getUserPhyFreqResponse、config/getUserPhyAntResponse、config/getUserPhyAntHeightResponse、user/getInfoResponse 和 qso/getListResponse。连接 `/ws` 后发送 `user/getInfo`，以 `getInfoResponse.callsign` 作为本机呼号过滤本机事件和日志，不写死呼号。主备可切换，只有主设备驱动主页、弹窗和语音；`/audio` 为 8 kHz、PCM16 LE 单声道。开机默认静音，静音时丢弃语音缓冲且不打开扬声器；双击 FMO 主页呼号切换静音/发声，左侧纵向滑动按位置映射 0–100% 音量（底部 0、顶部 100%），与电台/CW/SSTV 语音互斥。`getUserPhyDeviceNameResponse` / `getUserPhyAntResponse` 是本机 FMO 的本地“可达性”配置（描述本机手台/QTH，不作为远端呼入者信息显示）；远端手台与 QTH/天线通过 APRS-IS 的 FMO V4 BEACON `RIG:` / `ANT:` 获取（`ANT:` 通常是用户填写的 QTH），当前 `/events` 的 `qso/callsign` 不含这两个字段，APRS 未取得时不显示手台和天线占位。

通联日志保存在 NAND `/nand/ham_toolbox/fmo_qso.bin`（最多 4096 条，每条 48 字节）；按“规范化呼号 + UTC 日期”去重，不按 `logId`；`P-`、`P.` 前缀统一去前缀作为普通呼号用于显示、匹配、日志和本地通联次数统计。开机自动同步近三天，每 120 秒检查增量并只追加新增记录；日志页提供“全量同步”，遍历所有已连接设备。WebSocket 回调只把新增记录放入 PSRAM 队列，由独立的 `fmo_store` 任务（8192 字节栈）完成 LittleFS/NAND 写入与回收，避免在 4 KB WebSocket 任务栈中做文件系统操作。当前呼号出现时由本地日志统计通联次数，未通联或次数尚未确认显示黄色空心 `☆`，已通联显示黄色实心 `★` 和数字。`fmo_store` 任务每 30 分钟从本地日志重建通联次数表并写入 NAND `/nand/ham_toolbox/fmo_qso_counts.csv`（列 `callsign,count,last_seen_utc`，按次数降序）；次数未变化时不重复写 NAND。

当前 FMO 4.3.5 的 `/events` 呼号事件实测只携带 `callsign`、`grid`、`isSpeaking`、`isHost`、`crossServer`，没有 GPS 经纬度或远端设备字段；呼入位置优先使用 APRS BEACON 中的坐标，其次提取事件 `latitude/longitude`、`lat/lon/lng` 及 `gps/location/position/coordinates` 子对象，最后回退 Maidenhead 网格。反向地址优先按 GPS 反查省/市/区县，BigDataCloud 失败后回退 Nominatim；没有 GPS 才用网格反查。GPS 缓存未命中时先复用同一网格的已缓存地址，界面不会在反查失败时回退显示经纬度，而是继续显示地址或网格。反查结果持久缓存到 NAND `/nand/ham_toolbox/geo_cache.bin`（最多 256 条，保存 GRID/GPS 键、地址、经纬度与更新时间）：同时带 GPS 和网格的事件会同时登记 `GPS:` 与 `GRID:` 两项，之后的网格呼入可直接命中缓存；GPS 键按 4 位小数归一化，缓存 24 小时内直接复用，过期或离线时仍可显示旧地址并在联网后刷新。过长地址在固定视口内横向循环滚动。`/ws` 的 `getUserPhy...` 与 `getCordinateResponse` 仅描述本机 FMO 硬件，不用于远端呼号的位置或手台/天线；bg5esn.com 公开文档中远端 RIG/ANT 只出现在 FMO V4 APRS BEACON（`RIG:` / `ANT:`，需对方启用可达性广播），没有公开的 WebSocket 远端手台/天线查询接口。设备上已移除“报文”按钮和原始报文窗口。

设备优先从 `https://map.fmo.net.cn/` 的 FMO 地图数据后端按需读取台站快照（`https://map.srv.ink/v401/api/bootstrap`）：快照缓存在 PSRAM 30 分钟，只截取匹配呼号的单个 JSON 对象，不整包解析；优先使用完整含 `-SSID` 的 `id`，并读取 `client.rig`、`client.antenna`、`lat/lng`、`lastSeen` 或服务端 `rawAprs`，命中后强制更新本地缓存和当前呼入信息。地图无该台站或请求失败时，回退多个只读 APRS-IS 节点（`china.aprs2.net` / `asia.aprs2.net` / `rotate.aprs2.net` / `euro.aprs2.net` / `noam.aprs2.net:14580`，`pass -1`，`filter u/APFMO4`），解析 `FMO-V4,BEACON,...` 的源呼号（保留 `-SSID`）、坐标、APRS `F` 符号表以及 `RIG:` / `ANT:` 字段并持久缓存到 NAND `/nand/ham_toolbox/aprs_reach.bin`（最多 256 个呼号）：缓存为空时直接插入；已有缓存时，若当前收到时间与缓存时间相差超过 2 小时则比较内容，不同才更新并写 NAND，相同只刷新内存时间。与 FMO 呼入呼号匹配时优先精确匹配含 SSID 的完整呼号；FMO 硬件只提供基础呼号时，同一基础呼号优先选择 APRS 符号为 `F` 的地图/APRS台站；软件客户端优先选择同一基础呼号的 `-16` SSID，再选择最新及字段最完整的记录，并兼容旧版缓存中省略 SSID 的记录。原始 APRS-IS 行没有逐包时间戳，因此使用设备收到 BEACON 的本地 UTC 时间作为比对时间。

FMO 语音消息头（64B，小端序）中的 `vendor`（偏移 2，4B）用于可靠区分设备来源：保留区 `0x0000–0x0FFF` 与正式区 `0x3000–0xFFFFFFFF` 为无线电/FMO 硬件（呼号橙色），实验区 `0x1000–0x1FFF` 与软件区 `0x2000–0x2FFF` 为社区/软件客户端（呼号白色）；语音协议解析还会校验版本、总长、帧数和 CRC32。AI Passport `P-`/`P.` 前缀归为蓝色并去掉前缀用于显示、统计和日志匹配；显式 `source` 字段或 `vendor` 优先；没有这些字段的现有事件若携带规范六位/八位 Maidenhead 网格（前四位大写、后两位小写，如 `PM01eu`）归为 FMO 设备，全大写或空网格归为软件客户端。该规则不依赖呼号白名单，同一呼号在软件和 FMO 数据之间切换时会按事件即时变色。

## 架构

| 路径 | 职责 |
| --- | --- |
| main/ | 组合根：Recovery、NVS、共享 Wi‑Fi、媒体服务、GSP 与控制器启动 |
| components/app_core/ | 可移植算法：精选业余通信卫星目录/传播、SSTV 通告解析、短波与空间天气、CW、Robot36 SSTV、FMO JSON/语音协议 |
| components/app_media/ | 设备适配：Wi‑Fi、Open-Meteo/HamQSL、NTP、网络电台、ES8311、NAND 星历与 FMO 日志、NMEA UART、BMI270、多主机 WebSocket 与 FMO 语音播放 |
| components/app_ham/ | GSP 主页面与子页面、中文字体、控制器、3D 轨道/天空 Canvas 绘制与 Host 适配器 |
| components/app_display/ | CO5300/CST9217 的 GSP 显示与触摸初始化 |
| components/cjson/ | FMO/天气 JSON 解析所用 cJSON 1.7.18 |
| tests/ | 可移植核心算法自动测试 |

设备构建不编译 host/ 目录；Host CMake 复用同一份 app_ham.c 与 app_core 源码。GSP 静态文本由 GSPC 烘焙，运行期中文通过嵌入的 Noto Sans SC 子集由 FreeType 渲染。

## 构建

工作区要求 Python 3.10+、Git 2.28+，ESP-IDF 必须为固定提交 7b9cc1ac79f865983f59bb8ff3ff43eb74ff1dbe。推荐使用工作区低噪声构建器：

~~~powershell
python submodule\esp-mosaico-utils\mosaico-tools\skills\idf-low-noise-build\scripts\idf_low_noise_build.py --project projects\ham_toolbox --idf-path C:\Users\ADM\Desktop\esp-mosaico-vibe-26.0.5\.tools\esp-idf-pinned build
~~~

项目 CMake 对 libpng 1.6.59 强制预先包含 sys/_types.h，并关闭该目标的 ccache direct mode，以兼容固定 ESP-IDF/Newlib 组合；未修改 managed_components。

`mosaico.py` 在 Windows 上为构建、校验和安装子进程统一设置 `CREATE_NO_WINDOW`，通过命令行更新设备时不会再弹出额外 CMD 窗口。

## 模拟器

首次先完成一次 Host 构建：

~~~powershell
python mosaico.py project sim --project projects\ham_toolbox --headless --duration 3
~~~

运行期中文需要传入动态字体。项目自带以下有界场景：

- tools/sim_fmo_hosts.json：FMO 设备页添加 fmo1/fmo2、主备切换、从服务器弹窗进入设备页
- tools/sim_fmo_ui.json：弹出层点击收起、开机默认静音、双击呼号切换静音/音量、收藏/活跃/全部标签
- tools/sim_emenv.json：电磁环境概览与 HF 波段页
- tools/sim_satellite.json / tools/sim_satellite_3d.json：卫星检索、键盘输入与 3D 轨道
- tools/sim_home_weather.json：主页天气详情与左滑返回
- tools/sim_gesture.json：整页左右滑动中间帧与完成状态

所有场景均执行真实 Host C 控制器和官方 sim_bridge，而非只渲染静态场景。

## NMEA 与硬件配置

主板没有内置 GNSS。menuconfig 的 HAM Toolbox media and NMEA 中可启用可选 NMEA UART，并配置端口、TX/RX GPIO 与波特率；默认关闭。启用后读取 $GPRMC/$GNRMC/$GPGGA/$GNGGA（9600 baud、8N1），有效定位优先于设置坐标，用于首页、天气、中文 QTH 地址、传播和卫星观测点。未定位时自动回退到设置坐标；位置变化会重新请求区县地址。

Wi‑Fi 默认读取 Vibe Mode 共享配置；若通过局域网配置页重新配网，则应用自有覆盖凭据存入 NVS `ham` 命名空间，并仍以 RAM-only 方式交给 Wi‑Fi 驱动。FMO 多主机列表与主设备索引、位置、自定义卫星列表与显示设置同样保存在 NVS ham 命名空间；FMO 通联日志保存在 NAND。

## 局域网配置页

设备启动 Wi‑Fi APSTA：已配置时连接路由器，同时保留临时热点 `HAM-Toolbox-XXXX`（密码 `hamtoolbox`，地址 `http://192.168.4.1`）。连入路由器后也可直接访问设备局域网 IP（例如 `http://192.168.8.47`）。页面提供：

- Wi‑Fi 扫描、SSID/密码保存并在线重连；网页配网凭据保存在 NVS `ham` 命名空间，作为 Vibe Mode 共享配置的显式覆盖。
- 位置、海拔、时区、音量、CW 音调/WPM、自定义电台 URL 和 FMO 主机设置；保存后设备界面在 500 ms 内同步生效。
- 关注卫星管理：按名称或 NORAD 编号分页检索精选业余通信星历，添加或移除最多 32 颗手动关注卫星；列表与设备卫星页共用 NVS `ham/tracked`，保存后设备界面在 500 ms 内同步。SSTV 通告产生的临时关注项单独返回为 `auto_tracked`，不会混入手动列表。
- 当前网络、热点、校时、星历、天气和 FMO 连接状态。

接口：`GET /`、`GET /api/status`、`GET /api/satellites?q=&offset=`、`POST /api/satellites`、`POST /api/scan`、`POST /api/wifi`、`POST /api/settings`。

## 已验证范围

- 固件目标 esp32s31 完整编译通过。
- 可移植核心测试通过：CW 合成音流解码、Robot36 编码→解码闭环、FMO JSON/收藏排序/活跃列表/来源与网格规则、语音消息头 CRC32 与 `vendor` 来源区间、`user/getInfoResponse` 本机呼号过滤、GPS 字段提取、`P.`/`P-` 前缀规范化、空间天气 XML 与短波条件、53 颗精选业余目录检索、SSTV 通告窗口解析、ISS 过境计算及四向重力姿态映射。
- GSP 原生模拟器场景通过：FMO 场景覆盖开机默认静音、双击音量切换、弹窗点击收起、8 向罗盘、紧贴罗盘的大字号单行方位/距离、全屏省界地图、两位置标记/连线安全边距、手台与天线大字、服务器卡片及收藏/活跃/全部标签；主菜单场景覆盖上下滚动、CW 入口与关于页返回；`emenv_sim` 验证电磁环境概览与 HF 波段页。
- 最新 esp32s31 固件已构建并刷入：`ham_toolbox.bin` 为 7,138,480 字节，`ui_apps.bin` 为 961,104 字节，低于 1 MiB 分区上限；构建仅保留既有未使用函数提示。FMO 地图、卫星星图与 SSTV 画布通过 `CONFIG_ESP_GSP_CANVAS_SLOTS=3` 共存。
- 互动模块已改用官方 `mosaico_interact` 驱动，启动时清空 6 颗 WS2812 并将模块 LED 输出亮度固定为 0，按键/Dot-Dash 与 LDR 自动亮度继续工作；亮度命令改由 GSP 渲染线程串行写入 CO5300，避免与屏幕刷新争用 SPI 总线。
- 真机已刷入最新固件并稳定运行（`ham_toolbox.bin` 7,138,480 字节、`ui_apps.bin` 961,104 字节；Boot ID `7909091676929583509`，`firmware_mode=normal`、`crash_count=0`）。星历目录为 53 颗精选业余通信/SSTV/SSDV/APRS 卫星，默认关注 8 颗；FMO 弹出页来源框按 FMO 黄色、软件白色、AI PassPort 蓝色显示。`/api/status` 增加 `sstv_event_count`、`sstv_auto_count` 和调度状态字段；当前网络无法解析 AMSAT-UK/ARISS 域名且 ARISS 直连 IP 超时，因此设备状态为 `sstv_schedule_updated=false`，会每 30 分钟重试并在源可达时自动生效，同时继续使用内置星历文件。仍需在源可达网络或提供可达镜像后验证真实 SSTV 通告自动进出，以及 FMO 真机语音、BMI270 实体转向、摄像头取帧、SSTV 射频链路、LDR 亮度观感和 UART NMEA 外设。
