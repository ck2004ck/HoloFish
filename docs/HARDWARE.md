# 硬件清单与引脚 · Hardware reference

## 硬件清单

| 用途 | 本项目使用的硬件 | 固件对应的规格 |
| --- | --- | --- |
| 鱼缸主机 | 原 50 mm ESP32-S3 小鱼缸一体板 | 8 MB Flash，OPI PSRAM 配置，ST7789 240 × 240 SPI 屏，QMI8658 六轴 IMU，板载 I²S 麦克风输入 |
| 手持喂食器 | M5Stack StickS3（K150） | ESP32-S3-PICO-1-N8R8，8 MB Flash，8 MB Octal PSRAM，1.14 英寸 ST7789P3 135 × 240 屏，BMI270 六轴 IMU，板载按键、电池及 USB-C |
| 安装与配置 | 能传输数据的 USB 线、电脑、家庭 2.4 GHz Wi-Fi | 电脑写入固件。手机或电脑访问同网段的鱼缸后台 |

“50 mm”来自原鱼缸一体板的项目记录。当前资料能确认显示、传感器接口和固件引脚。鱼缸一体板的厂牌、商品 SKU、供电原理图及麦克风芯片型号待实物确认。PlatformIO 的 `esp32-s3-devkitc-1` 是构建配置名。替换电路板前需逐项核对显示驱动、接口、引脚、Flash 和 PSRAM。

两台设备都是 ESP32-S3，外设映射和 Flash 布局有各自的配置。给鱼缸用 `鱼缸_50mm`，给 StickS3 用 `喂食器_StickS3`。

## 鱼缸引脚

以下为原一体板在 v1.4 固件中的信号定义。数值是 ESP32-S3 GPIO 编号。

| 模块 | 信号 | GPIO / 配置 |
| --- | --- | --- |
| ST7789 显示 | SCLK、MOSI | GPIO 11、8 |
| ST7789 显示 | CS、DC、RST | GPIO 9、10、12 |
| ST7789 显示 | SPI 时钟 | 40 MHz，固件未分配 MISO |
| QMI8658 IMU | SDA、SCL | GPIO 4、5，I²C 400 kHz |
| QMI8658 IMU | I²C 地址 | 固件探测 `0x6B` 和 `0x6A` |
| I²S 麦克风输入 | BCLK、WS、DIN | GPIO 3、1、2，22.05 kHz |
| 底部 LED 控制 | 控制输出 | GPIO 7，启动时置低 |
| 持久存储 | Wi-Fi、设置与生物记录 | 内部 Flash 的 NVS；v1.4 不需要 TF 卡 |

引脚来自 [显示与整机初始化](../src/main.cpp)、[IMU 驱动](../src/imu_input.cpp)、[I²S 麦克风驱动](../src/snap_input.cpp) 和 [鱼缸 PlatformIO 配置](../platformio.ini)。

## StickS3 按键与发声

| 控件 | 固件映射 | 用途 |
| --- | --- | --- |
| KEY1 | M5Unified `M5.BtnA`，对应设备 A 键 | 短按喂食或放生一次；在捞鱼模式长按约 800 ms |
| KEY2 | M5Unified `M5.BtnB`，对应设备 B 键 | 循环切换喂食、放鱼、捞鱼 |
| 电源键 | StickS3 板载电源键 | 开关机、进入下载模式 |

项目通过 M5Unified 的 `M5.Buzzer` 接口播放短提示音，鱼缸端提供画面反馈。发声元件按实物板型核对，固件沿用 M5Unified 板级映射。官方 StickS3 规格及下载模式见 [M5Stack StickS3 文档](https://docs.m5stack.com/en/core/StickS3)。

## English hardware summary

- **Aquarium:** Original 50 mm ESP32-S3 all-in-one board with an 8 MB flash layout, OPI PSRAM configuration, a 240 × 240 ST7789 SPI display, a QMI8658 IMU and an I²S microphone input. The retail model and board vendor are unconfirmed.
- **Feeder:** M5Stack StickS3 (K150), with ESP32-S3-PICO-1-N8R8, 8 MB flash, 8 MB octal PSRAM, a 135 × 240 ST7789P3 display and a BMI270 IMU. Use the built-in A and B buttons.
- **Setup:** A USB data cable, a computer and a home network with 2.4 GHz Wi-Fi. Flash each board with its matching image. [StickS3 specifications and download mode](https://docs.m5stack.com/en/core/StickS3)
