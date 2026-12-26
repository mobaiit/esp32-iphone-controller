# ESP32 iPhone Controller

带触摸屏的 ESP32-S3 iPhone 控制器。基于 [Manina AI](https://github.com/onehumanbeing/esp32-iphone-agent)（ESP32 iPhone Agent by Henry Yuan）开源方案迭代：在保留其全部能力的基础上，换用带屏开发板，给设备加上一块能看连接状态、能点着配对和切换手机的屏幕。

> 状态：固件已完成集成并本地编译通过（1,571,965 B，构建方法见 [`firmware/BUILD.md`](firmware/BUILD.md)）。实机验证进行中。

## 背景：Manina AI 方案

Manina AI 是一套开源的「AI 操作真 iPhone」方案，核心是一块 ESP32-S3 小板，充当 AI 的眼睛和手：

- **眼睛**：iPhone 开启屏幕镜像，画面经 AirPlay 传到板子，板子把 H.264 流转发给控制端，模型由此看到手机屏幕。
- **手**：板子模拟蓝牙 / USB 键盘鼠标，借助 iOS 辅助触控（AssistiveTouch）完成点按、滑动和打字。无需越狱，无需开发者账号。
- **控制端**：iPhone 上的 Manina AI App，或电脑上的命令行工具 `esp32agent`。模型看画面、发指令，形成「看屏 → 操作 → 验证」的闭环。

Manina 的生态比较完整：App 负责配对引导、设备管理和模型调度，手机端就能完成全部操作，不依赖电脑。本项目面向的是另一种使用方式——以电脑为控制中心、需要在多台手机之间切换的场景，因此把配对与切换也搬到了设备屏幕上。

## 本项目做了什么

底子是 Manina 的开源固件（`hardware/hid_bridge`），AirPlay 接收转发、蓝牙 HID、CLI 链路全部保留，与 Manina AI App 和 `esp32agent` 命令行保持兼容。硬件换成立创·实战派 ESP32-S3（自带 2.0 寸触摸屏），并在固件上迭代了屏幕控制层：

- **状态屏**：手机 HID、电脑 CLI、Wi-Fi / IP、AirPlay 四条链路的连接状态一屏看清，不再靠猜。
- **点屏配对**：任意时刻点「配对新手机」即打开 180 秒配对窗口，屏幕显示倒计时、蓝牙名和取消按钮；超时或取消自动关闭，已绑定手机的重连不受影响。开机不再是唯一的配对机会，也无需重启或重新插电。
- **手机槽位**：最多保存 4 台已配对手机，点选即切换——不重新配对、不重启。切换时先释放全部 HID 输入，只接受选中的目标手机，避免旧手机抢占或留下卡住的按键。
- **设备端管理**：断开当前手机、清除单个槽位、清除全部绑定都在屏幕上完成，清除类操作带二次确认。
- **实体键兜底**：长按 BOOT 键 1.5 秒同样可打开配对窗口。

一句话：Manina 是无屏的眼睛加手；本项目给它加了一块能看状态、能点着配对切换的屏幕，其余能力不变。方案对比详见 [`docs/manina-vs-ours.md`](docs/manina-vs-ours.md)。

## 实际使用方式：电脑端闭环，不走 App

与 Manina 的 App 模式不同，本项目实际采用的是**电脑端闭环**，不依赖手机 App：

- **看屏**：iPhone 通过 AirPlay 把画面镜像到 Windows 电脑（AirPlay-Windows 等接收端），电脑端助手截取投屏画面，Agent 由此看到手机当前界面。
- **操作**：Agent 在电脑上决策后，经蓝牙把指令发给 ESP32，ESP32 以 BLE HID 鼠标/键盘操作 iPhone（辅助触控把指针动作转成点按与滑动）。
- **验证**：操作后再次截图对比，形成「截图看屏 → 蓝牙发指令 → ESP32 点按 → 再截图验证」的闭环。

这条链路里，ESP32 只负责执行 HID 动作，画面不经 ESP32 转发；屏幕则专门用来看连接状态、配对和切换手机。三者分工明确：电脑负责看和想，ESP32 负责动手，板载屏幕负责设备管理。

## 与 Manina App 方案的硬件区别

两套方案的芯片都是 ESP32-S3，区别在板子和分工：

| | Manina App 方案 | 本项目 |
|---|---|---|
| 板子 | Seeed XIAO ESP32S3 小板，无屏幕 | 立创·实战派 ESP32-S3，带 2.0 寸触摸屏 |
| 画面路径 | 手机镜像投给板子，板子转发给 App/模型 | 手机镜像直接投到 Windows 电脑，电脑截图看屏，画面不经板子 |
| 决策端 | 手机上的 Manina AI App（或电脑 CLI） | 电脑端 Agent，不走 App |
| 板子职责 | 眼睛（收画面转发）+ 手（HID 操作） | 只做手（蓝牙 HID 操作）+ 屏幕管配对/切换/状态 |
| 配对 | 开机头 3 分钟窗口 | 任意时刻点屏打开，不用重启 |
| 换手机 | 重新走配对流程 | 屏幕点选已绑定槽位直接切换 |
| 指针校准 | App 内自动校准 | 电脑端截图自动校准，同样无需手动 |

也就是说，Manina 的板子是「眼睛加手」，本项目的板子是「手加控制面板」：看和想交给电脑，动手交给 ESP32，配对切换交给板载屏幕。

**兼容性**：本项目保留上游的 AirPlay 接收转发与 CLI 链路，固件层面与 Manina AI App、`esp32agent` 命令行保持兼容。日常使用走上面的电脑端闭环；需要时也可以切回 App 模式——手机镜像投给板子、由 App 决策操作，两种方式共用同一块板子和同一套配对记录，不用刷不同固件。

**指针校准**：蓝牙 HID 是相对坐标（免校准的绝对指针上游仅支持 USB），必须先校准。在兼容底座之上，本项目新增电脑端截屏校准：投屏到 Windows 后截屏看指针，自动归零、测移动映射、点按后截图验证微调，全程无需手动。详见 [`docs/pc-pointer-calibration.md`](docs/pc-pointer-calibration.md)。

## 硬件

目标板：**立创·实战派 ESP32-S3**（`LCKFB-SZPI-ESP32-S3-VA`）

| 项目 | 参数 |
|---|---|
| 主控 | ESP32-S3（双核 240 MHz，Wi-Fi + Bluetooth 5 LE） |
| 存储 | Flash 16 MB，PSRAM 8 MB（N16R8） |
| 屏幕 | 2.0 寸 IPS，ST7789，SPI，320×240 横屏 |
| 触摸 | FT6336 电容触摸，I2C |
| USB | 原生 USB（TinyUSB CDC）+ CH340K 串口，双口刷机/日志互不干扰 |

板级引脚与初始化细节见 [`firmware/boards/lckfb_szpi_esp32s3/board_config.h`](firmware/boards/lckfb_szpi_esp32s3/board_config.h)。

## 架构

```text
┌─────────────┐   BLE HID 鼠标/键盘    ┌──────────────┐
│   iPhone    │ ◄──────────────────── │  ESP32-S3    │
│ Assistive-  │                        │  控制器      │
│ Touch       │ ─── AirPlay 镜像 ───►  │              │
└─────────────┘                        │ 触摸屏：状态 │
                                       │ 配对 / 切换  │
┌─────────────┐   BLE / Wi-Fi / USB    │              │
│ 电脑 / Agent│ ◄────────────────────► │ CLI + 视频   │
└─────────────┘   指令、状态、视频转发  └──────────────┘
```

固件结构：

- `firmware/hid_bridge/`：Fork 自上游的固件主体（BLE HID、AirPlay、CLI 链路）。
- `firmware/hid_bridge/src/boardui/`：自研屏幕 UI（ST7789 驱动 + FT6336 触摸 + 状态/配对/槽位页面），无第三方显示库依赖。
- `firmware/hid_bridge/ui_adapter.cpp`：UI 与蓝牙层之间的适配层（配对窗口、槽位模型、切换与清除）。
- `firmware/test/ui_test/`：独立 UI 验证工程，可单独编译刷入检查屏幕与触摸。

## 构建

需要 arduino-cli + ESP32 core 3.x + NimBLE-Arduino。完整命令、离线安装方法和刷机步骤见 [`firmware/BUILD.md`](firmware/BUILD.md)。刷机前请先备份原固件，以便随时恢复。

## 使用

1. 刷入固件后，屏幕显示状态页。
2. 点「配对新手机」，在 iPhone「设置 → 辅助功能 → 触控 → 辅助触控 → 设备 → 蓝牙设备」中选择本设备完成配对。
3. 在 iPhone 控制中心打开屏幕镜像，投到 Windows 电脑（AirPlay-Windows）；电脑端截图看屏，经蓝牙给 ESP32 发指令操作手机。
4. 换手机时点「切换手机」选择目标槽位即可；配对新手机随时可点，不需要重启设备。

## 路线图

- [x] 屏幕状态页、点屏配对、手机槽位切换、单槽/全部清除
- [x] 全固件集成编译，兼容 Manina App 与 esp32agent CLI
- [ ] 实机验证：触摸方向、配对落槽、切换抢占、AirPlay/CLI 回归
- [ ] 断开当前手机的屏幕按钮
- [ ] OTA、恢复模式、日志导出

## 致谢与许可证

Based on [ESP32 iPhone Agent](https://github.com/onehumanbeing/esp32-iphone-agent) by Henry Yuan (Manina AI).

主体代码为 MIT 许可证，见 [`LICENSE`](LICENSE) 与 [`NOTICE`](NOTICE)；`firmware/hid_bridge/src/airplay/` 为 UxPlay 移植的 GPL-3.0 代码，发布包含 AirPlay 的固件二进制时须按 GPL-3.0 提供对应源码。公开演示、视频或帖子请注明上游来源。
