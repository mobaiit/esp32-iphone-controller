# Firmware TODO

## P0 — 硬件信息确认

- [x] 立创·实战派 ESP32-S3：ST7789 2.0" IPS 240×320 SPI、FT6336 电容触摸 I2C 0x38
- [x] 引脚：MOSI40/CLK41/DC39/BL42（低有效），CS 经 PCA9557(0x19) bit0，I2C SDA1/SCL2，BOOT 按键 GPIO0
- [x] 已填入 `boards/lckfb_szpi_esp32s3/board_config.h`
- [ ] 实机验证：触摸轴向映射、MADCTL 方向、面板偏移、背光极性
- [ ] 电池/充电/电量检测方式（状态页暂不显示电量）

## 进度（2026-12-26）

- [x] 自有 UI 模块 `src/ui/board_ui.cpp`：状态/配对/槽位/确认四页，触摸点按，BOOT 长按配对兜底
- [x] `src/ui/ui_ble_adapter.h` 接口契约（open_pairing/switch/clear_slot/clear_all）
- [x] 上游 Fork 集成：用户 2026-12-26 明确同意后复制 `hardware/hid_bridge` 进 `firmware/hid_bridge/` 并编译通过（1,571,965 B）
- [x] 适配层实现：`ui_adapter.cpp` + `ble_link.cpp` 槽位模型/单槽删除/切换释放输入

## P0 — 头条需求

- [x] 屏幕点「配对」随时打开配对窗口，不重启、不重新插电（开机默认关窗）
- [x] 配对倒计时、取消、超时关闭、成功自动落槽并成为目标
- [x] 已绑定手机槽位切换：不配对、不重启
- [x] 断开当前手机但保留绑定（适配层已实现，UI 入口待加按钮）
- [x] 清除单个槽位绑定；清除全部绑定二次确认
- [x] 切换/断开/清除前释放全部 HID 输入（`ble_hid_release_all`）
- [x] 非目标已绑定手机不能抢走 HID 目标（desired-phone trust gate）

## P1 — 状态与 UI

- [x] 主状态页：HID、CLI、Wi-Fi、AirPlay（电池无检测，暂不显示）
- [x] 配对页：设备名、倒计时、取消（失败原因待实机后补）
- [x] 槽位页：4 个槽位、连接状态、切换/清除（最近使用未做）
- [ ] 设置页：固件版本、板型、蓝牙名、IP、危险操作确认
- [ ] UI 任务与 BLE/AirPlay 核心任务解耦，状态变化驱动刷新

## P1 — 上游 Fork 集成

- [ ] 决定 Fork 基线版本与同步上游策略
- [x] 保留 LICENSE / NOTICE / GPL-3.0 AirPlay 声明（仓库根 + src/airplay）
- [x] `ble_pair_open_window/close/left_ms` 接入屏幕配对
- [x] `ble_link` 用户槽位模型与单槽删除（NVS `uislots`）
- [x] CLI 状态增加 `"pair"`/`"slot"` 字段
- [ ] 验证 App / CLI / HID 广告身份调度不互相饿死

## P2 — 验证与发布

- [ ] 新手机配对、旧手机抢连、切换超时、配对超时回归测试
- [ ] AirPlay 截图、点击、滑动、打字、锁屏唤醒回归测试
- [ ] USB 恢复刷机路径文档（原生 USB 与 CH340K 分工）
- [ ] OTA、日志导出、恢复模式
- [ ] GitHub 仓库名、公开/私有、许可证与 Release 流程确认后再上传
