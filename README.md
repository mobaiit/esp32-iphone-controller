# ESP32 iPhone Controller

带触摸屏的 ESP32-S3 iPhone 控制器。设备以蓝牙 HID 鼠标/键盘身份连接 iPhone，配合 iOS 辅助触控（AssistiveTouch）执行点按、滑动与键盘输入；板载屏幕用于查看连接状态，以及在设备端完成手机与电脑的配对、切换和配网。

本项目在 [Manina AI](https://github.com/onehumanbeing/esp32-iphone-agent)（ESP32 iPhone Agent by Henry Yuan）开源固件的基础上迭代，保留其 AirPlay 接收转发、蓝牙 HID 与 CLI 链路，与 Manina AI App 和 `esp32agent` 命令行工具保持兼容。Manina 的 App 生态完整，配对引导、设备管理和模型调度均可在手机端完成；本项目面向以 Windows 电脑为控制中心的场景，采用不依赖手机 App 的电脑端闭环，并将配对与切换操作移到设备屏幕上。

- 本仓库：https://github.com/mobaiit/esp32-iphone-controller
- 配套电脑端程序 Muse小助手：https://github.com/mobaiit/muse-helper

![立创·实战派 ESP32-S3 状态页：手机 HID 与电脑 CLI 已连接](docs/images/esp32-device.jpg)

## 系统组成

完整系统由三部分构成：

| 组件 | 角色 |
|---|---|
| [Muse小助手](https://github.com/mobaiit/muse-helper) | 运行于 Windows 电脑的常驻程序。接收 AI 或脚本经 MQTT（或文件通道，二选一）下发的指令；通过蓝牙向 ESP32 转发操作指令；集成 UxPlay 接收 iPhone 的 AirPlay 投屏，并提供全屏/区域截图供控制端看屏验证。 |
| 本项目固件（ESP32-S3） | 连接电脑与 iPhone 的桥梁。向电脑提供蓝牙 CLI 指令通道，向 iPhone 提供蓝牙 HID 鼠标/键盘；板载屏幕显示状态并管理配对、切换与配网。 |
| iPhone | 开启辅助触控后接受 HID 指针与键盘输入；通过 AirPlay 将屏幕镜像投到电脑。 |

```text
AI / 脚本 ──MQTT──► Muse小助手（Windows） ──蓝牙 CLI──► ESP32-S3 ──蓝牙 HID──► iPhone
                        ▲                                                    │
                        └──────────── AirPlay 投屏 + 截图验证 ◄──────────────┘
```

工作流程为闭环操作：控制端先截取电脑上的投屏画面确认 iPhone 当前界面，再经 Muse小助手向 ESP32 下发移动、点按或按键指令，操作后再次截图验证结果。画面直接投到电脑，不经 ESP32 转发；ESP32 只执行 HID 动作，板载屏幕只负责设备状态与管理。

固件同时保留上游的 AirPlay 接收与 CLI 链路，需要时可切回 Manina App 模式（手机镜像投给 ESP32、由 App 决策操作），两种模式共用同一固件与配对记录。

## 硬件

目标板为立创·实战派 ESP32-S3（`LCKFB-SZPI-ESP32-S3-VA`），主要参数如下：

| 项目 | 参数 |
|---|---|
| 主控 | ESP32-S3，双核 240 MHz，Wi-Fi + Bluetooth 5 LE |
| 存储 | Flash 16 MB，PSRAM 8 MB（N16R8） |
| 屏幕 | 2.0 寸 IPS，ST7789 驱动，SPI 接口，240×320（横屏使用） |
| 触摸 | FT6336 电容触摸，I2C 接口 |
| 按键 | BOOT（GPIO0，用户按键）；EN 为硬件复位键 |
| USB | 原生 USB（TinyUSB CDC）与 CH340K 串口双口，刷机与日志互不干扰 |

板级引脚与初始化细节见 [`firmware/boards/lckfb_szpi_esp32s3/board_config.h`](firmware/boards/lckfb_szpi_esp32s3/board_config.h)。屏幕片选由 I2C IO 扩展芯片 PCA9557 控制，初始化顺序为 I2C、扩展芯片、屏幕，顺序错误会导致灰屏，移植到其他板卡时需注意。

## 功能

- **双蓝牙身份**：手机连接 HID 身份（`ESP32 Agent XXXX`），电脑连接 CLI 指令身份（`CLI ESP32 Agent XXXX`），两条链路互不遮蔽；配对窗口只广播对应身份。
- **状态显示**：状态页显示手机、电脑各自的连接状态（未连接 / 等待配对 / 已连接，单一状态词，各页一致）及 Wi-Fi、AirPlay 状态。界面采用脏矩形局部刷新，仅重绘变化字段。
- **点屏配对与切换**：任意时刻在屏幕上打开配对窗口（180 秒倒计时，可取消），无需重启设备。已有配对时先显示当前配对设备再确认是否重新配对；取消或超时仅关闭等待窗口，不删除原配对记录，新配对成功才替换。已配对手机可在屏幕上点选切换，不重新配对、不重启；槽位数量不设固定上限（受 NimBLE bond 存储限制），超过 180 天未连接的配对记录自动清除。长按 BOOT 键约 1.5 秒同样可打开手机配对窗口。
- **设备端配网**：屏幕上开启配网热点，手机连接热点后在浏览器页面中选择家庭 Wi-Fi 并输入密码；热点仅在配网期间开启，成功、超时或取消后自动关闭。
- **亮度调节**：长按屏幕约 0.6 秒后上下滑动调节背光亮度，普通点击与滑动不误触发；亮度设置持久保存。
- **待机息屏**：60 秒无触摸进入待机页，背光降至当前亮度的 25%，页面显示休眠倒计时与「立即休眠」按钮；120 秒无触摸或点「立即休眠」后背光关闭（黑屏）。黑屏仅关闭背光，蓝牙、Wi-Fi 与 HID 保持工作；点按屏幕或短按 BOOT 唤醒，唤醒动作不触发页面按钮。配对、配网与确认页面不进入待机。

## 快速开始

### 1. 获取固件

预编译固件见 [Releases](https://github.com/mobaiit/esp32-iphone-controller/releases)，当前版本为 [`standby-20261227`](https://github.com/mobaiit/esp32-iphone-controller/releases/tag/standby-20261227)（附件 `esp32-iphone-controller-standby.bin`）。也可以按 [`firmware/BUILD.md`](firmware/BUILD.md) 自行编译（arduino-cli + ESP32 core 3.3.13 + NimBLE-Arduino 2.5.0）。

### 2. 刷机

日常升级只刷 app 分区，不清除 NVS 中的配对与配网记录：

```text
esptool --chip esp32s3 --port <串口> write-flash 0x10000 esp32-iphone-controller-standby.bin
```

整片合并镜像仅用于首次上板或分区表变更，刷写会清除全部配对与配网记录，刷后需重新配对、配网。串口号以当次枚举为准（CH340K 与原生 USB CDC 均可使用）。

### 3. 配对手机

在设备屏幕上点「配对手机」打开配对窗口，然后在 iPhone 上进入「设置 → 辅助功能 → 触控 → 辅助触控 → 设备 → 蓝牙设备」，选择 `ESP32 Agent XXXX` 完成配对。注意鼠标类 HID 设备不在普通蓝牙设置中出现，入口在辅助触控内。更换手机或重新配对前，建议先在旧手机上忽略该设备，避免抢连。

### 4. 配对电脑

安装并运行 [Muse小助手](https://github.com/mobaiit/muse-helper)，在设备屏幕上点「配对电脑」打开窗口，再在小助手的 ESP32 页面扫描并选择板子连接。连接后小助手即可经蓝牙向板子下发 `esp32 ping`、`esp32 move`、`esp32 click` 等指令，指令格式与接入方法见小助手仓库的 `AGENT.md`。

### 5. 投屏与操作

iPhone、电脑与 ESP32 需处于同一 Wi-Fi（同一局域网）。在 iPhone 控制中心打开屏幕镜像，投到电脑上的 Muse小助手（UxPlay，镜像名 `Muse-AirPlay`）；控制端截取投屏区域看屏，按校准参数换算坐标后下发指令，操作后截图验证。投屏窗口需保持可见，最小化或被遮挡时截图失效。

## 指针校准

蓝牙 HID 鼠标为相对坐标，设备只能发送相对移动量，无法获知指针在 iPhone 屏幕上的绝对位置，因此使用前必须校准：先将指针归零到屏幕左上角，再发送多组已知移动量、截图量取指针落点，拟合「移动量 → 屏幕像素」的线性映射（X、Y 分别拟合），之后按逆公式将目标像素换算为移动量。校准在电脑端完成，依赖投屏截图中可见辅助触控指针。

更换手机、投屏窗口位置或大小变化、指针被手动碰动后，映射失效，需重新归零校准。日常操作中每步点击后截图确认落点，不盲点。

## 已知限制

- 蓝牙 HID 不提供 Home 键，键盘系统快捷键（如 Cmd+H、Cmd+Space）经实测不触发 iOS 系统动作。退出全屏 App 需点按辅助触控圆点并选择「主屏幕」；底部上滑手势经 HID 模拟不可靠。
- 指针为相对坐标且受 iOS 指针加速影响，校准后仍存在数像素级误差，点击后需截图验证。
- ESP32-S3 的 Wi-Fi 与蓝牙共用单射频，视频转发与 BLE 指令并发时会相互影响；电脑端闭环模式下画面不经 ESP32，此问题主要影响 App 模式。
- 设备本身不含电池与电量监测电路，外接电源（充电宝、适配器等）的剩余电量无法在屏幕上显示。
- 息屏仅关闭背光，芯片不进入深睡，以保证 HID 连接不中断。

## 仓库结构

```text
firmware/hid_bridge/        固件主体（Fork 自上游：BLE HID、AirPlay、CLI 链路）
firmware/hid_bridge/src/boardui/  板载屏幕 UI（ST7789 驱动、FT6336 触摸、状态/配对/待机页面）
firmware/boards/            板级配置
firmware/BUILD.md           构建与刷机说明
docs/                       设计与对照文档
```

与上游方案的详细对比见 [`docs/manina-vs-ours.md`](docs/manina-vs-ours.md)。

## 致谢与许可证

Based on [ESP32 iPhone Agent](https://github.com/onehumanbeing/esp32-iphone-agent) by Henry Yuan (Manina AI)，在此致谢上游的开源工作。

本项目以 GNU Affero General Public License v3.0（AGPL-3.0）发布，完整文本见 [`LICENSE`](LICENSE)。

第三方组件保留其原许可证与署名，不因本项目采用 AGPL-3.0 而改变：上游 ESP32 iPhone Agent 的代码为 MIT 许可证，版权声明与署名要求见 [`NOTICE`](NOTICE)，使用、复制或修改上游部分时须保留其版权声明；`firmware/hid_bridge/src/airplay/` 为 UxPlay 移植的 GPL-3.0 代码，发布包含 AirPlay 的固件二进制时须按 GPL-3.0 提供对应源码；其他第三方许可证文件（如 `firmware/hid_bridge/LICENSE-ZECTRIX`）按其原条款执行。公开演示、视频或帖子请注明上游来源。
