# HoloFish v1.4 · 小鱼缸与 StickS3 喂食器

鱼缸采用固定 30 FPS 显示目标，保留时钟字号和“显示秒”开关。StickS3 的显示目标为 60 FPS，瓶身固定，瓶内海水、鱼和颗粒会随 IMU 输入晃荡。倾倒量和速度取决于角度与瓶口物料，回正后逐步补充。鱼缸会记住已确认的 BLE 喂食器地址，下次优先直连。

| 固件包 | 写入地址 | 适用场景 |
| --- | --- | --- |
| `完整0x0固件_v1.4.zip` | `0x0` | 首次安装或恢复。会清除 Wi-Fi、鱼缸设置、成长和蓝牙记忆 |
| `应用更新0x10000固件_v1.4.zip` | `0x10000` | 原项目同硬件、同引导、同分区且当前从 `app0` 启动。更新时关闭全片擦除 |

每个 ZIP 各含两份 BIN，分别用于原 50 mm ESP32-S3 鱼缸和 M5Stack StickS3 K150。按设备选对应文件，使用同名 SHA256 清单校验。已完成软件编译、离线回归和镜像校验，实际帧率、BLE 速度和稳定性仍待实机测量。

GitHub 下载时，完整包保存为 `HoloFish-v1.4-full-0x0.zip`，应用更新包保存为 `HoloFish-v1.4-app-0x10000.zip`。

[详细安装及首次配网](https://github.com/ck2004ck/HoloFish/blob/main/docs/INSTALL.md) · [硬件与引脚](https://github.com/ck2004ck/HoloFish/blob/main/docs/HARDWARE.md)

## English summary

HoloFish v1.4 targets 30 FPS on the aquarium and 60 FPS on the StickS3 controller. It adds tilt-dependent pouring, gradual upright refill and BLE reconnection using the last confirmed peer.

Each ZIP contains one aquarium BIN and one StickS3 BIN. Full images go at `0x0` and clear saved data. Application updates go at `0x10000` and require a matching `app0` installation with full-chip erase disabled. The firmware passed software and file validation. Actual frame rates and connection times await hardware measurements. [English quick start](https://github.com/ck2004ck/HoloFish/blob/main/docs/INSTALL.md#english-quick-start)
