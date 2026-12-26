# 系统架构（对照乐鑫 ESP-IDF 官方架构，2026-12-26 落地）

板子：立创实战派 ESP32-S3（LCKFB-SZPI-ESP32-S3-VA），Arduino core 3.3.13
（其下即 ESP-IDF）+ NimBLE 2.5.0。原则：**不推倒重写成纯 ESP-IDF**，
在现有工程内采纳官方的分层、状态机、事件/快照、看门狗、日志与
共存做法；每项写清采纳/不采纳及原因。

## 对照表：官方做法 → 我们现状 → 采纳与否

| 主题 | 乐鑫官方做法 | 我们现状与落地 | 采纳 |
|---|---|---|---|
| 组件化/BSP 分层 | ESP-IDF 以 component 为构建单元，`REQUIRES/PRIV_REQUIRES` 声明依赖；ESP-BSP 把具体板子的显示/触摸/音频初始化收进 BSP 组件，应用只调统一 API。[组件](https://documentation.espressif.com/projects/esp-idf/en/latest/esp32c5/api-guides/build-system-v2/creating-component.html) [ESP-BSP](https://github.com/espressif/esp-bsp) | 官方 BSP 不覆盖立创板（ST7789/FT6336/PCA9557/背光极性自维护）。已按层分工：`src/boardui/` 只做屏/触摸/页面，经 `ui_ble_adapter.h` 契约调核心，UI 不碰 NimBLE/GPIO 以外的业务；`ble_link`（广播/配对/槽位）、`cli_link`（电脑指令）、`netcfg/netprov`（Wi-Fi/配网）、`board_support`（板级标识）各管一摊。 | 采纳分层，不迁构建系统 |
| 任务/事件/队列 | 回调不阻塞、事件经 `esp_event`/队列解耦；应用优先级不能饿死系统任务（Wi-Fi 23、事件循环 20、lwIP 18、主任务 1）；栈用 `uxTaskGetStackHighWaterMark()` 实测。[速度优化](https://docs.espressif.com/projects/esp-idf/en/v5.4/esp32s3/api-guides/performance/speed.html) [事件循环](https://docs.espressif.com/projects/esp-idf/en/v5.1/esp32/api-guides/event-handling.html) [RAM](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/api-guides/performance/ram-usage.html) | BLE 回调只入队、命令在主任务串行执行、视频任务让路控制帧（既有）。本次新增：UI 只消费**状态快照**（`board_ui::Status`，含配对状态机字段），字段级比较才置脏；UI 任务栈水位每分钟自检，低于 1KB 进日志。任务表见下。 | 采纳 |
| BLE/Wi-Fi 共存 | S3 单 2.4GHz 射频时分复用；STA+BLE 稳定支持，SoftAP+BLE 性能不稳定；需软件共存开启，Wi-Fi 与蓝牙放不同核。[RF Coexistence](https://docs.espressif.com/projects/esp-idf/en/v5.2/esp32s3/api-guides/coexist.html) | STA 为常态，配网热点只在配网窗内短时开（180s 上限、成功/超时/取消自动关）；配对/握手期间控制帧优先、视频限流。UI 任务在 core0，BLE/视频/CLI 在 core1。 | 采纳 |
| NVS | 分 namespace、key≤15 字符、`nvs_commit` 才落盘、断电可恢复已提交数据；分区表变更可能截断 NVS。[NVS](https://docs.espressif.com/projects/esp-idf/en/release-v6.1/esp32/api-reference/storage/nvs_flash.html) | 配对客户端、手机槽位（`uislots`）、Wi-Fi 配置、亮度（`boardui`）分命名空间；只刷 app 分区不清 NVS；高频状态不写 NVS（亮度松手才存、槽位时间戳小时级）。 | 采纳 |
| 分区/OTA/回滚 | 双 OTA 槽 + `otadata`，新镜像待验证、自检通过才 mark valid，崩溃自动回滚。[分区表](https://docs.espressif.com/projects/esp-idf/en/v5.4/esp32s3/api-guides/partition-tables.html) [OTA](https://docs.espressif.com/projects/esp-idf/en/release-v5.4/esp32/api-reference/system/ota.html) | 现分区 `app3M_fat9M_16MB`：单个 3MB app + 大 FAT，无双 OTA 槽；上游 OTA 通道在本构建无入口。日常迭代靠 USB/串口只刷 app（0x10000）。改分区表会清 NVS 配对记录，收益（远程 OTA）当前用不上。 | 不采纳（暂缓，原因如左） |
| 电源管理 | DFS/自动 Light-sleep、Wi-Fi Modem-sleep（MIN_MODEM 默认、MAX_MODEM 可能丢广播）。[PM](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/system/power_management.html) [Wi-Fi 省电](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-guides/wifi-driver/wifi-performance-and-power-save.html) | USB 供电的控制器，HID 延迟与触摸响应优先。只做背光 PWM + 90s 变暗、IMU 125Hz；不做 Auto Light-sleep/MAX_MODEM。 | 不采纳整机休眠 |
| 看门狗/panic | TWDT 监视 idle 或订阅任务，订阅任务周期喂狗，超时打印并可 panic 重启；不要无条件喂狗掩盖卡死。[Watchdogs](https://docs.espressif.com/projects/esp-idf/en/v5.2-beta2/esp32/api-reference/system/wdts.html) | 主 loop 已订阅 8s TWDT 并在真实推进处喂。本次 UI 任务也订阅同一 TWDT（每轮 10ms 喂）：SPI/I2C 卡死时重启恢复屏幕，而不是冻屏。重启原因进状态 JSON `rst`。 | 采纳 |
| 日志分级 | `ESP_LOGE/W/I/D/V` + TAG，运行期按模块调级；高频路径不打 INFO。[Logging](https://docs.espressif.com/projects/esp-idf/en/v5.2/esp32c6/api-reference/system/log.html) | 统一 `board_log`（RAM 环 + USB 串口 + App 中继），行首模块标签 `ble:`/`cli:`/`ui:`/`net:`；本次 UI 流程事件（结果页、栈告警）经适配层进同一日志，UI 不直写 Serial。握手回复/MTU/配对结果都落日志，失败不静默。 | 采纳（标签化，未全量换 ESP_LOG 宏） |
| 内存/PSRAM | PSRAM 与 Flash 共用 cache，写 Flash 时不可访问；任务栈默认内部 RAM；DMA 描述符不能放 PSRAM。[External RAM](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-guides/external-ram.html) | 视频 GOP 大缓冲放 PSRAM；任务栈、UI 行缓冲、状态结构在内部 RAM；UI 不用整帧缓冲（脏矩形），不引入 LVGL/DMA 双缓冲（静态页收益低，见 ui-performance.md）。 | 采纳 |
| BLE 广播/连接/MTU | 广播间隔、连接间隔（central 定）、supervision timeout、peripheral latency；默认 ATT MTU 23 可协商更大，协议不能假设大 MTU。[BLE Connection](https://docs.espressif.com/projects/esp-idf/en/release-v5.0/esp32s3/api-guides/ble/get-started/ble-connection.html) | 两身份轮换广播（手机 HID / 电脑 CLI），配对窗只广播对应身份；订阅后主动请求 MTU 交换，握手回复发送结果（长度/MTU/成败）进日志，失败保留配对窗可重试。 | 采纳 |

## 分层与模块边界

```
板载 UI (src/boardui)        状态面板 / 控制面板 / 流程页 / 结果页
   │ 只读 Status 快照 ▲        │ 命令 ▼ (ui_ble_adapter.h 契约)
集成层 (ui_adapter.cpp)      把 UI 命令翻译成核心调用
   │
核心业务                     ble_link 配对状态机+槽位+广播轮换
                             cli_link 电脑配对/会话/指令
                             netcfg/netprov Wi-Fi STA/配网热点
                             hid_bridge.ino 主任务: 命令串行执行+快照发布
板级/BSP                     board_support 板标识; boardui 内 ST7789/
                             FT6336/PCA9557/QMI8658 驱动与引脚
```

规则：回调只入队不做重活；状态单一数据源在核心，UI 只订阅快照；
NVS 只在业务层写；日志统一 `board_log` 带模块标签。

## 任务表（本构建）

| 任务 | 核 | 优先级 | 栈 | 职责 |
|---|---|---|---|---|
| loopTask（主） | 1 | 1 | Arduino 默认 | 命令串行执行、状态快照发布（100ms）、TWDT 喂狗 |
| ble_tx | 1 | 3 | 6144 | BLE 通知发送（控制帧优先于视频） |
| cli_tcp / cli_usb | 1 | 3 | 4096 | 电脑指令链路读 |
| video / wv_* | 1 | 2-3 | 3072-6144 | AirPlay/视频（兼容保留，让路控制） |
| status | 1 | 1 | 4096 | 状态心跳 |
| board_ui | 0 | 2 | 6144 | 触摸 10ms 轮询、脏矩形绘制、TWDT、栈水位自检 |

## 业务状态机

### 配对窗（核心 `ble_link`，单一数据源）

```
NONE ──开窗(kind=1手机/2电脑)──▶ OPEN ──新 bond 落地──▶ PAIRED
                                  ├──倒计时 180s 到──▶ TIMEOUT
                                  └──用户取消/清除──▶ CANCELLED
```

- 结果与 kind 保留到下一次开窗；状态 JSON 暴露 `pair`（剩余秒）、
  `pairk`、`pairo`；UI 快照同名字段。屏幕据此进结果页，不再靠
  「窗口关了」猜成功还是超时。
- 一窗只配一台；手机窗只广播 App 身份、电脑窗只广播 CLI 身份，
  互不遮蔽；已配对的另一侧在窗内仍可重连。
- 重复点配对只进页面、不重置倒计时；点击全局 350ms 防重复锁。

### 流程闭环（UI）

每个流程都以结果页收尾：标题说清结果、正文说下一步。
配对成功/超时/取消、配网成功/超时（可再试一次）、切换中、
已断开（配对记录保留）、已清除/清除失败。短结果 2.5-3s 自动
返回，配对/配网结果等用户点「返回状态」或「再试一次」。
断开当前手机需二次确认；手动断开不删 bond。
配网成功只在「进入时未连接 → 新连上」时判定，已连接不误报。

## UI 分区（ui:2）

- 顶部页签「状态 | 控制」+ fw 版本；状态面板只看（板名、手机
  HID 含当前目标名、电脑 CLI、Wi-Fi、AirPlay、亮度手势提示），
  控制面板只操作（配对手机/配对电脑/切换手机/配网/断开当前手机
  大按钮）。流程页（配对/切换/确认/配网/结果）从控制面板进入。
- 底线不变：脏矩形局部刷新、字段级比较、倒计时只刷数字区、
  触摸 10ms、按下即高亮松手触发、上下滑调亮度、IMU 转屏、
  90s 变暗首触只唤醒（状态/控制/切换页）、未连接不用刺眼红、
  长名截断。字模 164 字全覆盖（含旧缺字「镜像」）。
- 状态 JSON `ui` 升为 2，电脑端可据此识别新版式。

## 本次构建

- 编译：1,659,838 字节（3MB app 分区 52%），全局变量 128,584 字节。
- 只刷 app 分区（COM8、460800），不清 NVS；刷后核启动日志与
  状态 JSON（`ui:2`、`pairo` 字段）。
