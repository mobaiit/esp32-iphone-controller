# 固件计划：Fork 增强 vs 重写

## 结论先行

**推荐 Fork 上游 esp32-iphone-agent 的 `hardware/hid_bridge` 固件，在现有目标板上增强，而不是从零重写。**

理由不是“上游已经完全满足需求”，而是它已经解决了最难、最容易踩坑的部分：BLE HID、App/CLI 双身份广告、bond 管理、AirPlay 接收转发、Wi-Fi/CLI 状态、StopWatch 屏幕 UI 原型，以及随时打开配对窗口的底层函数。我们要做的是把这些能力整理成用户明确要求的产品交互：点屏配对、槽位切换、单槽清绑定、状态一目了然。

重写只适合一种情况：用户决定第一版只要 BLE HID，不要 AirPlay、不要 esp32agent CLI 兼容，并且愿意接受重新验证 iOS 辅助触控、蓝牙重连、坐标校准和 Agent 闭环的成本。

## 已验证的目标硬件

目标不是新购开发板，而是用户现有、已经接好屏幕的 ESP32-S3 板：

- ESP32-S3 QFN56 revision v0.2，双核 240 MHz，Wi-Fi + Bluetooth 5 LE
- 内嵌 PSRAM 8 MB（AP_3v3）
- Flash 16 MB quad 3.3 V，N16R8 级别
- 40 MHz 晶振
- 原生 USB TinyUSB CDC composite（电脑上为 COM7，Espressif VID/PID）
- CH340K UART（电脑上为 COM8）
- 当前固件：esp32agent v0.2.18，HID mode = BLE

> 仓库中不得写入 MAC 地址、设备 ID、蓝牙地址、Wi-Fi 密码、MQTT/CLI 密钥等个人或设备标识信息。

### 关键缺失信息：屏幕

目前无法从芯片读出以下信息，必须由用户提供照片/购买链接/丝印，或通过实测确认：

- 屏幕尺寸与分辨率
- 显示驱动芯片（例如 ST7789、ILI9341、GC9A01、CO5300、SH8601 等）
- 接口类型（SPI / QSPI / 8-bit parallel / RGB）
- 引脚：CS、DC、RST、SCK、MOSI、MISO、BL、TE 等
- 是否带触摸；触摸芯片与 I2C/SPI 引脚、中断/复位脚
- 背光控制方式与默认亮度
- 屏幕方向、颜色顺序、是否需要反色/偏移
- 板上按键数量与 GPIO；若无触摸，按键就是配对/切换的主要输入
- 电池接口、充电芯片、电量检测方式（若有）

在这些信息确认前，固件必须采用**显示抽象层 + 板级配置头文件**，禁止把某块开发板的引脚写死在 UI 或蓝牙逻辑里。

## 上游源码只读检查结论

检查对象：`onehumanbeing/esp32-iphone-agent`，固件版本文件显示 v0.2.18。检查方式为只读查看文本；未执行、构建、测试或导入上游代码。

### 许可证

- 仓库主体：MIT License，Copyright (c) 2026 Henry Yuan。
- `NOTICE` 要求保留版权与 LICENSE，并建议公开项目署名 “Based on ESP32 iPhone Agent by Henry Yuan”。
- `hardware/hid_bridge/src/airplay/` 为 UxPlay 移植代码，GPL-3.0；链接该部分的固件二进制按 GPL-3.0 分发。
- 影响：如果保留 AirPlay 并发布固件二进制，必须准备 GPL-3.0 合规发布（对应源码、许可证、修改说明）。如果改成 BLE-HID-only 并移除 AirPlay/GPL 代码，许可证结构更简单，但失去看屏闭环。

### 配对窗口在哪里

核心文件：`hardware/hid_bridge/ble_link.cpp`

- `PAIR_WINDOW_MS = 3 * 60 * 1000`：配对窗口长度 3 分钟。
- `pairOpened`：窗口打开时间；开机时自然处于窗口内，`ble_unpair()` 后也会重置。
- `onAuthenticationComplete()`：新设备若不在已知 bond 列表且窗口已关闭，会删除其 bond 并断开连接。这正是用户现在换新手机搜不到/连不上的固件层原因。
- `ble_pair_window_open()`：查询窗口是否打开。
- `ble_pair_open()`：随时打开新配对窗口，保留已有 bonds。注释明确说明这是为电池供电、很少刚开机的 StopWatch 准备的。
- `ble_pair_close()`：立即关闭窗口；已绑定手机仍可重连。
- `ble_pair_left_ms()`：返回剩余时间，可直接驱动屏幕倒计时。

关键判断：**底层已经具备“随时打开配对窗口”的能力，缺的是在用户现有带屏板上提供点屏入口、槽位管理和清晰状态。** 这使 Fork 增强非常可行。

### BLE HID 与绑定在哪里

- `hardware/hid_bridge/ble_hid.cpp` / `ble_hid.h`：BLE HID 鼠标、键盘、Consumer Control 报告与就绪状态。
- `hardware/hid_bridge/ble_hid_target.h`：当前 HID 目标的 session/handle 管理，防止旧 session 命令误发到新目标。
- `hardware/hid_bridge/ble_link.cpp`：
  - NimBLE 安全设置：bonding、Just Works、LE Secure Connections。
  - `known[8]`：开机时已知的 bond 地址 + 窗口内新绑定的地址。
  - `phones[8]` 与 NVS `blephone`：记录哪些 bonded central 是手机 App/HID 目标，避免电脑误占键盘目标。
  - `ble_unpair()`：删除全部 bonds、清理 CCCD/peer 记录、忘记 CLI 客户端、断开全部 peer，并打开新配对窗口。
  - `nimble_cfg.h` 将 bond 槽位配置为 8；但这 8 个包含手机、App、电脑等不同角色，不能直接等同于 8 个用户手机槽位。
- `hardware/hid_bridge/ble_slots.h`：peer slot 与广告身份调度。板子同一时间只用一个 legacy advertising set，在 App 身份与 CLI 身份之间切换；这是多链路共存的核心约束。

当前缺口：

- 没有面向用户的“手机槽位”模型：名称、最近使用、目标选择、单槽删除。
- `ble_unpair()` 是全清，不是单槽清除。
- 切换已绑定手机目前更多依赖谁先连接/谁订阅 HID，而不是用户在屏幕上明确指定目标。
- 需要新增目标选择策略：切换时断开当前 HID peer，只接受选中的 bonded phone 成为 HID target，其他已绑定手机即使连上也不能抢走输入。

### CLI 链路在哪里

- `hardware/hid_bridge/cli_link.cpp` / `cli_link.h`：CLI 的 BLE 协议、配对与会话；CLI 新配对同样受 `ble_pair_window_open()` 限制。
- `hardware/hid_bridge/cli_tcp.cpp`：Wi-Fi TCP CLI 链路。
- `hardware/hid_bridge/cli_usb.cpp`：USB serial CLI 链路。
- `hardware/hid_bridge/ble_link.cpp` 同时承载 App BLE GATT、CLI BLE 身份和 BLE HID，广告身份由 `ble_slots.h` 调度。

设计注意：屏幕点「配对」时，要明确打开的是手机 HID/App 配对、CLI 配对，还是两者都打开。建议 UI 分开显示，默认「配对新手机」只开放手机侧；电脑 CLI 配对走单独入口或维护模式，避免陌生电脑趁手机配对窗口接入。

### Wi-Fi / AirPlay 状态在哪里

- `hardware/hid_bridge/netcfg.cpp` / `netcfg.h`：Wi-Fi 热点/家庭网络、IP、网络模式与重连。
- `hardware/hid_bridge/wifi_video.cpp`、`wifi_video_tcp.cpp`、`video_link.cpp`：视频转发链路与统计。
- `hardware/hid_bridge/src/airplay/`：AirPlay 接收实现（GPL-3.0）。
- `hardware/hid_bridge/hid_bridge.ino` 的 `statusJson()` 已汇总：固件版本、USB 状态、网络模式、IP、AirPlay 状态、视频帧率/码率、BLE MTU/PHY、peer 数、CLI 链路、owner、HID 状态与模式等。

关键判断：状态数据已经齐全，屏幕 UI 不需要重新发明状态采集，只需要把 `statusJson()` 背后的状态整理成统一 `DeviceStatus` 模型，再同时供给屏幕与 CLI。

### 屏幕 UI 现状

- `hardware/hid_bridge/stopwatch_ui.cpp` / `stopwatch_ui.h`：M5Stack StopWatch 的屏幕任务、按键、触摸、振动与状态更新接口。
- `hardware/hid_bridge/stopwatch_pages.cpp`：状态页与配对页绘制；配对页已有倒计时、取消提示。
- `stopwatch_ui.cpp` 中长按蓝键 1.5 秒调用 `ble_pair_open()`，黄键可调用 `ble_pair_close()` 取消。
- `hardware/hid_bridge/board_support.cpp` / `board_support.h`：板级初始化、电池、状态字段与固件 target 标记；目前只有 StopWatch、Note4、标准板等目标。

关键判断：上游已经证明“带屏 + 随时配对”这条路走得通；我们要做的是把 StopWatch 专用 UI 抽象成可适配用户现有屏幕的 UI，并补齐槽位切换。

## Fork 增强方案

### 1. 板级支持层

新增目标板配置，不改蓝牙核心逻辑：

```text
firmware/
  boards/
    user_esp32s3_display/
      board_config.h      # 屏幕驱动、分辨率、引脚、触摸、按键、背光、电池
      board_display.cpp   # 显示驱动适配
      board_input.cpp     # 触摸/按键事件
      board_power.cpp     # 电池/充电状态（若硬件支持）
  include/
    display_hal.h         # UI 只依赖抽象接口
    input_hal.h
    device_status.h
    ble_manager.h
  src/
    ui/
    ble_manager/
    status/
```

`board_config.h` 在屏幕信息未确认前只放占位宏与注释，不填猜测引脚。

### 2. BLE Manager

在上游 `ble_link.cpp` 之上或内部新增用户层管理：

- `open_pairing(slot)`：调用现有 `ble_pair_open()`，记录目标槽位与倒计时；只允许新 bond 落入该槽位。
- `cancel_pairing()`：调用 `ble_pair_close()`，回到 bonded-only。
- `switch_to_slot(slot)`：释放全部 HID 输入，断开当前 HID peer，设置 `desiredPhone`，等待目标手机重连并订阅 HID；不打开配对窗口。
- `disconnect_current()`：断开当前手机但保留 bond。
- `clear_slot(slot)`：只删除该槽位 bond 与 NVS 元数据；若该槽位正在连接，先释放输入并断开。
- `clear_all()`：复用上游 `ble_unpair()` 的全清逻辑，但 UI 必须二次确认，并说明 CLI/App 也会被忘记。
- `list_slots()`：合并 NimBLE bonds、`phones[]` 记录与用户槽位元数据，输出名称/状态/最近使用。

需要特别验证：iOS 对 BLE HID 的重连行为、辅助触控设备列表显示名称、旧手机在附近时是否抢连、切换时是否需要临时改变广告内容或拒绝非目标 peer。

### 3. UI 状态模型

统一状态结构至少包含：

- 当前槽位、目标槽位、HID 连接状态
- 配对状态与剩余秒数
- CLI 连接方式与状态
- Wi-Fi 模式、IP、AirPlay 状态
- 电池、充电、固件版本、板型
- 最近一次错误（配对超时、切换超时、槽位已满、目标未响应）

屏幕刷新应由状态变化驱动，避免 UI 任务阻塞 BLE/AirPlay；上游 StopWatch 已采用独立 UI 任务，这个模式应保留。

### 4. 安全策略

- 配对窗口只能由设备屏幕/实体键触发；默认 180 秒，倒计时可见，可取消。
- 配对窗口打开期间，屏幕持续提示，避免用户无意中长期开放。
- 新 bond 只能写入用户选择的空槽位；槽位满时必须先清除或覆盖，并二次确认。
- CLI 配对与手机配对分开授权；不要因为手机配对窗口打开，就默认允许新电脑获得 CLI 控制权。
- 清除绑定、恢复出厂、OTA 等危险操作需要长按或二次确认。

## 重写方案评估

### BLE-HID-only 重写

优点：

- 代码量小，屏幕与蓝牙状态机可完全按产品需求设计。
- 若不使用 AirPlay/GPL 代码，许可证更简单。
- 不受上游 App/CLI 双身份广告与历史兼容约束。

缺点：

- 失去 AirPlay 看屏与 esp32agent CLI 兼容，Agent 闭环要另找画面来源。
- iOS BLE HID 的重连、辅助触控、坐标、打字、锁屏唤醒等细节要重新验证。
- 后续若想加回 AirPlay，等于再做一遍上游已经完成的工作。

### 全功能重写

不推荐。AirPlay 接收、BLE 多身份广告、CLI 加密会话、视频转发、HID 仲裁都已在上游实现并经过实机迭代；重写成本高、风险大，且很难在短期内达到同等稳定性。

## 风险清单

- **屏幕未知**：驱动、引脚、触摸未确认前无法真正点亮 UI；这是当前第一阻塞项。
- **广告身份竞争**：App、CLI、HID 共用一个 legacy advertising set，配对/切换时必须避免某一链路长期饿死。
- **iOS 重连抢占**：旧手机在附近时可能自动重连并抢走 HID 目标；切换策略必须能拒绝非目标 peer。
- **Bond 槽位混用**：NimBLE 8 个 bond 槽位包含手机、电脑等角色，用户槽位数量要保守设计，建议先做 4 个手机槽位。
- **输入卡住**：切换/断开前若不释放按键与鼠标按钮，旧手机可能留下持续输入状态。
- **AirPlay 与 BLE 共存**：Wi-Fi 推流、BLE 视频、CLI 命令同时工作时，内存与射频竞争明显；UI 刷新不能阻塞核心任务。
- **许可证**：保留 AirPlay 就必须处理 GPL-3.0 发布义务；仓库公开前要决定许可证与署名方式。
- **OTA 与恢复**：改固件后必须保留 USB 串口恢复路径，避免刷坏后无法救回；原生 USB 与 CH340K 双串口是优势，要在文档中写清用途。

## 实施顺序

1. 确认屏幕型号/驱动/引脚/触摸/按键，填入 `board_config.h`。
2. 只做显示 HAL 与状态页，先证明屏幕能稳定显示 HID/CLI/Wi-Fi/AirPlay 状态。
3. 接入点屏配对：打开窗口、倒计时、取消、成功落槽。
4. 实现槽位模型与已绑定切换、断开、单槽清除。
5. CLI 状态增加当前槽位与配对/切换状态，电脑端操作前可校验目标。
6. 回归 AirPlay 截图、点击、滑动、打字、锁屏唤醒、旧手机抢连、配对超时等场景。
7. 决定仓库名与公开/私有，完成 LICENSE/NOTICE/第三方声明后再上传 GitHub。
