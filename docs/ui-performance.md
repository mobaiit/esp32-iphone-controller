# 板载 UI 性能经验（2026-12-26 调研落地）

来源：LVGL/ESP32 显示优化资料、TFT_eSPI 社区经验、MicroPythonOS 性能文档。
- https://www.skillsdirectory.com/skills/esmail-sarhadi-esp32-lvgl-and-displays
- https://forge.hackers.town/Wrewdison/Spectra-Mesh/src/commit/f2778cdd9ac75a803d5a0938b78fedffc08c5740/TDECK_LVGL_TOUCH_OPTIMIZATION.md
- https://docs.micropythonos.com/apps/app-performance/
- https://forum.lvgl.io/t/how-to-improve-ui-speed-to-remove-flickering-tearing-on-my-display-dma-and-two-buffers/17439
- https://github.com/Bodmer/TFT_eSPI/discussions/3432

## 关键结论与本项目落地

1. **SPI 屏只做局部刷新**：320x240 RGB565 整帧 153,600 字节，40MHz SPI 理论约 30ms/帧，整页重绘必然闪/卡。LVGL 默认 partial refresh，只刷脏矩形。
   - 落地：静态部分（标题/标签/按钮）进页画一次；状态字段、倒计时数字、槽位行只在值变化时清该矩形重画；相同文本不重画（set_text 无条件 invalidate 是常见坑）。
2. **SPI 时钟 40MHz 是实际天花板**：ESP32-S3 SPI 由 80MHz 整数分频，60MHz 会落到 40，下一步只有 80；ST7789 规格与短排线信号完整性决定 40 稳妥，80 需实测且只加速 flush 部分。
   - 落地：保持 40MHz，不盲目超频。
3. **DMA + 双缓冲**适合动画/滚动：两块 1/5~1/10 屏的内部 DMA RAM 缓冲，一块传一块画；缓冲别放 PSRAM（与面板抢总线、拷贝更贵）。TFT_eSPI 在 S3 上 DMA 有已知坑（无 CS 场景等）。
   - 取舍：本项目 4 个静态页面、无动画，局部刷新后单次更新只有几百~几千字节，引入 LVGL/DMA 双缓冲性价比低，不改架构。若将来加动画/列表滚动，再评估 esp_lcd + DMA 条带缓冲。
4. **字形绘制批量化**：逐像素开 SPI 窗口是最慢路径。按水平连续段合并 fill，或预渲染字形到行缓冲一次 push。
   - 落地：字形按水平 run 合并；fill_rect 用整行缓冲一次 writeBytes。
5. **触摸与任务调度**：轮询间隔直接决定点击延迟感知；UI 任务优先级略高于后台、延时 10ms 级；按下立即高亮反馈，不等松手/页面画完。
   - 落地：UI 任务 10ms 轮询、优先级 2、按下先高亮再切页；切页只画新页静态部分一次。
6. **避免无谓 invalidate**：周期定时器只检查变化，倒计时按秒变化才重画数字区；状态推送先字段级比较再置脏。
