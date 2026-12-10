# HoloFish 小鱼缸与手持喂食器

**HoloFish · Desktop Pixel Aquarium & BLE Feeder**

HoloFish 是运行在 50 mm ESP32-S3 小屏上的桌面像素鱼缸。用 M5Stack StickS3 倾倒瓶中的食物或小生物，也可以按键投喂、放生和捞鱼。鱼缸会显示抢食、吃到食物和成长动画，家庭局域网后台可以调整显示和管理生物。

[安装与首次使用](docs/INSTALL.md) · [硬件与引脚](docs/HARDWARE.md) · [English quick start](docs/INSTALL.md#english-quick-start)

## 当前版本 v1.4

- 鱼缸固定 30 FPS 显示目标，支持独立显示时间、秒和 Wi-Fi 图标。
- 喂食器显示目标 60 FPS。瓶身固定，水、鱼和颗粒跟随姿态晃荡。瓶口有物料时随倾角倒出，回正后逐步补充。
- 蓝牙记住上次成功连接的喂食器，下次优先直连。后台可管理连接及清除记录。
- 鱼缸支持小鱼、水母、海马和章鱼。生物共享 17 只上限，在场饲料最多 8 粒。

固件的编译、离线回归及文件校验已完成。帧率目标、无线连接时长和设备稳定性仍待实机测量。[详细版本说明](docs/v1.4/发布说明.md)

## 下载与安装

| 设备 | 完整安装 | 应用更新 |
| --- | --- | --- |
| 原 50 mm ESP32-S3 鱼缸 | 鱼缸_50mm_完整0x0_v1.4.bin | 鱼缸_50mm_应用更新0x10000_v1.4.bin |
| M5Stack StickS3 K150 喂食器 | 喂食器_StickS3_完整0x0_v1.4.bin | 喂食器_StickS3_应用更新0x10000_v1.4.bin |

完整安装写入 **`0x0`** 并清除旧设置、Wi-Fi、成长和蓝牙记忆。应用更新写入 **`0x10000`**，要求同硬件、同引导和分区布局、当前从 `app0` 启动。两块板各用自己的 BIN。[v1.4 固件下载](https://github.com/ck2004ck/holofish/releases/tag/v1.4)

## 从源码构建

安装 Python 和 PlatformIO Core，在仓库根目录执行。

```sh
python tools/embed_web.py
pio run -e esp32s3
pio run -d feeder -e sticks3
```

| 目录 | 用途 |
| --- | --- |
| `src/` | 鱼缸渲染、传感器、网络及 BLE 管理 |
| `feeder/src/` | StickS3 界面、物料模拟及 BLE 遥控 |
| `shared/` | 两端共享协议和倾倒规则 |
| `web/` | 局域网后台和配网页面 |
| `tests/` | 软件回归和本地模拟 |

[第三方依赖与许可说明](THIRD_PARTY_NOTICES.md)

## English overview

HoloFish is a virtual desktop aquarium for the original 50 mm ESP32-S3 board. An M5Stack StickS3 K150 acts as a Bluetooth LE controller. Tilt it to pour virtual food or creatures, or use its buttons to feed, release and scoop. The aquarium dashboard runs on the home network.

Use the binary for your exact device. Full images go at `0x0` and clear saved data. Application-only images go at `0x10000` on a compatible `app0` installation with full-chip erase disabled. [Installation and first use](docs/INSTALL.md#english-quick-start) · [Hardware reference](docs/HARDWARE.md#english-hardware-summary)
