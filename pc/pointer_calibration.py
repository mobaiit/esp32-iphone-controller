"""电脑端指针三点校准（自实现，思路借鉴 hi-unc1e/esp32-iphone-agent 的三点定位法，致谢见 README）。

蓝牙 HID 是相对坐标。流程：固件 `home` 把指针推到左上角归零，再依次发
`move 200 0` / `move 400 0` / `move 600 0`（Y 同理），每步截图量指针落点，
对 counts→像素做最小二乘线性拟合 pixel = span*counts + offset，之后目标
像素坐标按逆公式换算成相对移动量。

截图来源与指令通道都是可插拔接口；本模块不直接操作任何设备。
指针检测为帧差分质心法：移动前后两帧相减，变化区域质心即落点近似。
限制：画面本身在动（视频/动画）时会误检；指针变淡、与背景同色时可能漏检；
实机使用前需在静态画面上校准，并以点击后截图验证兜底。未实机验证。
"""
from __future__ import annotations

import json
import math
import subprocess
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable, Protocol, Sequence

CALIBRATION_COUNTS = (200, 400, 600)


@dataclass
class AxisMap:
    span: float    # 像素 / count
    offset: float  # counts=0 时的像素位置（归零角落附近）

    def to_pixel(self, counts: float) -> float:
        return self.span * counts + self.offset

    def to_counts(self, pixel: float) -> float:
        if self.span == 0:
            raise ValueError("span 为 0，校准无效")
        return (pixel - self.offset) / self.span


@dataclass
class Calibration:
    x: AxisMap
    y: AxisMap
    screen_w: int
    screen_h: int
    created_at: float = field(default_factory=time.time)
    valid: bool = True

    def counts_for_pixel(self, px: float, py: float) -> tuple[int, int]:
        """从归零角落出发到达目标像素所需的相对移动量。"""
        if not self.valid:
            raise RuntimeError("校准已失效，需重新校准")
        return round(self.x.to_counts(px)), round(self.y.to_counts(py))

    def invalidate(self) -> None:
        """切换手机/投屏分辨率变化/指针被手动碰动后调用。"""
        self.valid = False

    def to_json(self) -> str:
        return json.dumps({
            "x": vars(self.x), "y": vars(self.y),
            "screen_w": self.screen_w, "screen_h": self.screen_h,
            "created_at": self.created_at, "valid": self.valid,
        }, ensure_ascii=False, indent=2)

    @classmethod
    def from_json(cls, text: str) -> "Calibration":
        d = json.loads(text)
        return cls(AxisMap(**d["x"]), AxisMap(**d["y"]),
                   d["screen_w"], d["screen_h"], d["created_at"], d["valid"])


def fit_axis(counts: Sequence[float], pixels: Sequence[float]) -> AxisMap:
    """最小二乘拟合 pixel = span*counts + offset。"""
    if len(counts) != len(pixels) or len(counts) < 2:
        raise ValueError("至少需要两个标定点")
    n = len(counts)
    mc, mp = sum(counts) / n, sum(pixels) / n
    denom = sum((c - mc) ** 2 for c in counts)
    if denom == 0:
        raise ValueError("标定点 counts 不能相同")
    span = sum((c - mc) * (p - mp) for c, p in zip(counts, pixels)) / denom
    return AxisMap(span=span, offset=mp - span * mc)


def fit_residual(axis: AxisMap, counts: Sequence[float], pixels: Sequence[float]) -> float:
    """拟合残差 RMS（像素），过大说明指针加速非线性或落点检测出错。"""
    return math.sqrt(sum((axis.to_pixel(c) - p) ** 2
                         for c, p in zip(counts, pixels)) / len(counts))


# ---- 可插拔接口 -----------------------------------------------------------

class CommandChannel(Protocol):
    def send(self, command: str) -> str: ...


class FrameSource(Protocol):
    def grab_gray(self) -> tuple[int, int, bytes]:
        """返回 (宽, 高, 灰度字节)。"""
        ...


class Esp32AgentChannel:
    """经 esp32agent CLI 发固件指令（home / move dx dy [speed] / click）。"""

    def __init__(self, argv_prefix: Sequence[str] = ("npx", "-y", "esp32agent")):
        self.argv_prefix = list(argv_prefix)

    def send(self, command: str) -> str:
        # CLI 的具体子命令以 esp32agent 帮助为准；此处只拼装、不预设未验证的语法。
        raise NotImplementedError(
            "请按本机 esp32agent 版本实现 send()，或注入自定义 CommandChannel")


class FileFrameSource:
    """从截图文件读帧（如小助手区域截图落盘后转成的 PPM/PGM）。

    支持二进制 PGM(P5)/PPM(P6)；PNG/JPEG 请先由调用方转码，或注入自定义源。
    """

    def __init__(self, path: str | Path):
        self.path = Path(path)

    def grab_gray(self) -> tuple[int, int, bytes]:
        data = self.path.read_bytes()
        parts, idx = [], 0
        while len(parts) < 4:
            while idx < len(data) and data[idx:idx + 1].isspace():
                idx += 1
            if data[idx:idx + 1] == b"#":
                idx = data.index(b"\n", idx)
                continue
            end = idx
            while end < len(data) and not data[end:end + 1].isspace():
                end += 1
            parts.append(data[idx:end]); idx = end
        idx += 1
        magic, w, h, maxval = parts[0], int(parts[1]), int(parts[2]), int(parts[3])
        if maxval != 255:
            raise ValueError("仅支持 maxval=255 的 PGM/PPM")
        raw = data[idx:]
        if magic == b"P5":
            return w, h, raw[:w * h]
        if magic == b"P6":
            gray = bytes((raw[i] * 299 + raw[i + 1] * 587 + raw[i + 2] * 114) // 1000
                         for i in range(0, w * h * 3, 3))
            return w, h, gray
        raise ValueError(f"不支持的格式 {magic!r}")


class CallbackFrameSource:
    """把任意截图回调（小助手截图、AirPlay 窗口区域截取等）适配为帧源。"""

    def __init__(self, grab: Callable[[], tuple[int, int, bytes]]):
        self._grab = grab

    def grab_gray(self) -> tuple[int, int, bytes]:
        return self._grab()


# ---- 指针落点检测（帧差分质心） ------------------------------------------

def detect_pointer(before: tuple[int, int, bytes],
                   after: tuple[int, int, bytes],
                   threshold: int = 24,
                   direction: tuple[int, int] = (1, 0)) -> tuple[float, float] | None:
    """两帧差分定位移动后指针。变化像素含旧位置与新位置两簇，用 2-means 分簇，
    取沿移动方向更靠前的一簇质心，避免质心落在新旧位置中间。无显著变化返回 None。"""
    w, h, a = before
    w2, h2, b = after
    if (w, h) != (w2, h2):
        raise ValueError("两帧尺寸不一致")
    pts = [(i % w, i // w, abs(a[i] - b[i]))
           for i in range(w * h) if abs(a[i] - b[i]) > threshold]
    if not pts:
        return None
    # 以沿方向投影的最小/最大点为初始簇心
    proj = lambda p: p[0] * direction[0] + p[1] * direction[1]
    centers = [min(pts, key=proj)[:2], max(pts, key=proj)[:2]]
    if centers[0] == centers[1]:
        centers = [centers[0], centers[0]]
    for _ in range(20):
        groups = [[], []]
        for p in pts:
            d0 = (p[0] - centers[0][0]) ** 2 + (p[1] - centers[0][1]) ** 2
            d1 = (p[0] - centers[1][0]) ** 2 + (p[1] - centers[1][1]) ** 2
            groups[0 if d0 <= d1 else 1].append(p)
        new = []
        for g, c in zip(groups, centers):
            if not g:
                new.append(c); continue
            sw = sum(p[2] for p in g)
            new.append((sum(p[0] * p[2] for p in g) / sw,
                        sum(p[1] * p[2] for p in g) / sw))
        if new == centers:
            break
        centers = new
    return max(centers, key=lambda c: c[0] * direction[0] + c[1] * direction[1])


# ---- 三点标定流程 ----------------------------------------------------------

def calibrate(channel: CommandChannel, frames: FrameSource,
              counts: Sequence[int] = CALIBRATION_COUNTS,
              settle_s: float = 0.6,
              sleep: Callable[[float], None] = time.sleep) -> Calibration:
    """归零 → X 三点 → 归零 → Y 三点 → 拟合。任一步测不到指针即抛错，不盲算。"""
    def measure_axis(axis: str) -> AxisMap:
        channel.send("home"); sleep(settle_s)
        prev = frames.grab_gray()
        moved, pixels, prev_counts = [], [], 0
        for c in counts:
            delta = c - prev_counts
            channel.send(f"move {delta} 0" if axis == "x" else f"move 0 {delta}")
            sleep(settle_s)
            frame = frames.grab_gray()
            point = detect_pointer(prev, frame, direction=(1, 0) if axis == "x" else (0, 1))
            if point is None:
                raise RuntimeError(f"{axis} 轴 {c} counts 处未检测到指针，校准中止")
            moved.append(c)
            pixels.append(point[0] if axis == "x" else point[1])
            prev, prev_counts = frame, c
        return fit_axis(moved, pixels)

    x = measure_axis("x")
    y = measure_axis("y")
    w, h, _ = frames.grab_gray()
    channel.send("home")
    return Calibration(x=x, y=y, screen_w=w, screen_h=h)


if __name__ == "__main__":
    # 纯数学自检演示，不连接任何设备。
    demo = Calibration(fit_axis([200, 400, 600], [210, 410, 610]),
                       fit_axis([200, 400, 600], [105, 205, 305]), 480, 870)
    print(demo.to_json())
    print("目标像素 (240, 435) 需移动 counts:", demo.counts_for_pixel(240, 435))
