# Manina AI 方案与我们的方案

## Manina AI（上游开源方案）

- 硬件：一块 ESP32-S3 小板（官方推荐 Seeed XIAO ESP32S3），没有屏幕。
- 原理：板子当 iPhone 的眼睛和手。手机开屏幕镜像，画面经 AirPlay 传给板子再转发给模型看；板子模拟蓝牙/USB 键盘鼠标，靠 iOS 辅助触控完成点按、滑动、打字。不用越狱。
- 控制端：iPhone 上的 Manina AI App（App Store），或电脑上的命令行 esp32agent。模型看画面、发指令。
- 短板：板子没屏幕，看不到连接状态；新手机配对只在开机头 3 分钟开放，错过要重启；换手机要重新走配对流程。

## 我们的方案

- 底子：直接用 Manina 的开源固件（esp32-iphone-agent 的 hid_bridge），AirPlay、蓝牙 HID、命令行控制全部保留，兼容原来的 App 和 CLI。
- 硬件换成立创·实战派 ESP32-S3，自带 2.0 寸触摸屏。
- 在固件上迭代加了屏幕控制：
  - 状态屏：手机 HID、电脑 CLI、Wi-Fi、AirPlay 连接状态一眼可见。
  - 点屏配对：任意时刻点「配对新手机」打开 180 秒配对窗口，带倒计时和取消，不用重启、不用掐开机时间。
  - 手机槽位：最多存 4 台已配对手机，点一下切换，不重新配对、不重启；单台清除、全部清除都在屏幕上完成，带二次确认。
- 一句话：Manina 是无屏的眼睛加手，我们给它加了一块能看状态、能点着配对切换的屏幕，其余能力不变。

基于 ESP32 iPhone Agent by Henry Yuan（Manina AI），MIT 许可证；AirPlay 部分为 GPL-3.0，声明见仓库 LICENSE / NOTICE。
