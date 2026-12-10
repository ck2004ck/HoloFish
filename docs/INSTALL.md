# 安装与首次使用 · Installation guide

本说明适用于 HoloFish v1.4 的原 50 mm ESP32-S3 鱼缸和 M5Stack StickS3 K150 手持喂食器。首次安装建议两端都使用 v1.4。先核对你的设备与固件文件名。[硬件规格与鱼缸引脚](HARDWARE.md)

## 1. 准备文件

在 [v1.4 Release](https://github.com/ck2004ck/holofish/releases/tag/v1.4) 选择下面的一种安装方式。解压后，一个 ZIP 中有两份 BIN，每台设备只选对应的一份。

| 安装场景 | 下载包 | 鱼缸文件 | StickS3 文件 | 写入地址 |
| --- | --- | --- | --- | --- |
| 首次安装、恢复，或无法确认旧分区/启动槽位 | `完整0x0固件_v1.4.zip` | `鱼缸_50mm_完整0x0_v1.4.bin` | `喂食器_StickS3_完整0x0_v1.4.bin` | **`0x0`** |
| 在原项目同布局的既有安装上更新应用 | `应用更新0x10000固件_v1.4.zip` | `鱼缸_50mm_应用更新0x10000_v1.4.bin` | `喂食器_StickS3_应用更新0x10000_v1.4.bin` | **`0x10000`** |

**完整安装会清除旧 Wi-Fi、设置、成长和蓝牙记忆。** 应用更新要求相同硬件、引导程序与分区布局，设备当前必须从 `app0` 启动。选择应用更新时关闭全片擦除，只写一个应用 BIN。使用过第三方 OTA 的 StickS3 可能从 `app1` 启动，须先确认所在槽位。两类固件选一套，应用地址请逐字核对为 **`0x10000`**。

GitHub 下载的 ZIP 实际保存为 `HoloFish-v1.4-full-0x0.zip` 或 `HoloFish-v1.4-app-0x10000.zip`。可用 Windows PowerShell 校验下载文件。对照 Release 中对应的 SHA256 JSON，检查 ZIP 的 `archive.sha256` 或 BIN 在 `files` 下的 `sha256`。

```powershell
Get-FileHash -Algorithm SHA256 -LiteralPath './HoloFish-v1.4-full-0x0.zip'
```

## 2. 进入下载模式

准备一根支持数据传输的 USB 线和电脑。建议一次只接一台目标设备，并关闭占用其端口的串口监视器。Windows 的“设备管理器 → 端口（COM 和 LPT）”可帮助辨认插拔时出现的端口。端口号以你电脑当前显示为准。

- **50 mm 鱼缸**：如果原板标注 BOOT 和 RESET/EN，按住 BOOT，短按 RESET/EN，松开 RESET 后再松开 BOOT。若按键标注或布局不同，使用原板供应商给出的 ESP32-S3 下载模式步骤。鱼缸一体板的具体按键布局尚未核实。
- **StickS3 K150**：用 USB-C 数据线连到电脑，长按电源键直到绿色 LED 闪烁，再松手。设备进入下载模式，端口可能重新枚举。[M5Stack 下载模式说明](https://docs.m5stack.com/en/core/StickS3)

## 3. 烧录一台设备

下列步骤以 Windows 上 Espressif 的 Flash Download Tools 为例。[Espressif 下载工具](https://www.espressif.com/en/support/download/other-tools)

1. 打开工具，芯片选择 **ESP32-S3**，进入 USB 串口对应的下载界面。
2. 在文件表中只勾选一行，选择当前设备的 BIN，将该行地址填成上表对应的 `0x0` 或 `0x10000`。Flash 容量按 **8 MB**。工具支持时启用 **DoNotChgBin / 保留镜像设置**，保留镜像中的 Flash 模式与频率。
3. 在串口下拉框选择当前设备，初次可选 **115200**。应用更新请关闭 **Erase All**，直接点写入按钮。完整镜像自带启动所需组件，按文件表的一行写入即可。
4. 点 **START**，等待工具显示 **FINISH** 或写入成功。完成前保持连接和供电。
5. 退出下载模式并重启设备。鱼缸有 RESET/EN 时短按复位，也可按设备方式重新上电。StickS3 用电源键恢复正常启动。确认当前设备有正常画面，再处理第二台。

若工具连不上，先核对 USB 线、下载模式和当前端口。若写入显示成功但屏幕空白，核对 BIN 所属硬件、写入地址和镜像模式设置。使用应用包后仍显示旧版时，先检查设备当前是否从 `app0` 启动。

## 4. 让鱼缸加入家庭 Wi-Fi

1. 首次启动时，用手机或电脑连鱼缸热点 **`yu`**。手机提示“无互联网”时，选择继续保留连接。
2. 若配网页未自动弹出，用浏览器打开 [http://192.168.4.1/](http://192.168.4.1/)。
3. 扫描或输入家庭 **2.4 GHz** Wi-Fi 名称与密码，可填写鱼缸显示名。点 **保存并连接**，等待页面显示家中路由器分配的 IP。若页面短暂失联，可回到热点页面点 **重新检查连接状态**。
4. 记下 IP 后，点 **已记下 IP，结束配网**。把手机切回家庭 Wi-Fi，浏览器访问刚才记下的 `http://<鱼缸的IP>/`。支持 mDNS 的家庭网络也可打开 [http://holofish.local/](http://holofish.local/)。
5. 后台可调整时钟、秒、字号、Wi-Fi 图标，或展开 **生物管理** 增删生物。鱼缸下次开机自动连接已保存的 Wi-Fi，联网后自动对时。

后台供家庭局域网访问，无管理密码。若后台打不开，检查手机与鱼缸是否在同一个可互访的网络，并在路由器设备列表确认最新 IP。

## 5. 连接并使用喂食器

1. 正常握持 StickS3，开机后保持静止约一秒，让 IMU 完成校准。
2. 鱼缸会自动尝试发现 `FishFeeder`。也可在鱼缸后台展开 **蓝牙喂食器管理 → 扫描**，选中 **FishFeeder → 连接**；若已自动连接，等状态显示 **投食通道已建立** 即可使用。
3. 短按 **KEY2 / B** 循环切换 **喂食 → 放鱼 → 捞鱼**。在喂食或放鱼模式，可短按 **KEY1 / A** 发出一次操作，也可先回正，再向瓶口方向倾倒并保持片刻。物料到达瓶口后才会实际送出，继续倾倒可以连续出料，回正后开始补充瓶内物料。
4. 在捞鱼模式，长按 **KEY1 / A** 约 **800 ms** 捞一次。再次操作前先松开按键。成功后可在鱼缸上看到抄网动画。
5. 执行成功后喂食器响一次提示音。若画面卡在满容量，先让鱼吃掉在场饲料，或在鱼缸后台释放生物名额。若更换喂食器，可在后台点 **忘记喂食器**，再扫描并连接新设备。

## English quick start

1. Download a v1.4 package from [Releases](https://github.com/ck2004ck/holofish/releases/tag/v1.4). Choose the **50 mm aquarium** BIN for the aquarium and the **StickS3** BIN for the controller.
2. For a clean installation, flash the full image at **`0x0`**. This clears saved Wi-Fi, settings, growth and remembered BLE peers. For a compatible installation booting from `app0`, flash the matching application image at **`0x10000`** with full-chip erase disabled.
3. Connect one board at a time with a USB data cable. On StickS3, hold the power button until the green LED flashes, then release. On the aquarium, follow the board supplier's ESP32-S3 download-mode procedure. Select **ESP32-S3**, **8 MB** flash and the correct port in the flashing tool. Keep the image's flash settings, write the BIN, and restart after success.
4. For first-time setup, connect to the aquarium's **`yu`** hotspot and open [192.168.4.1](http://192.168.4.1/). Enter your 2.4 GHz Wi-Fi details, note the assigned address, and reconnect your phone to the home network. Open the assigned IP or [holofish.local](http://holofish.local/) if mDNS is available.
5. Power on the StickS3 while holding it still. Wait for the aquarium to connect to **FishFeeder**, or scan from the aquarium's Bluetooth panel. **B** changes mode. **A** feeds or releases once in the relevant mode, and a hold of about **800 ms** scoops once in scoop mode. Tilt to pour and return upright to refill.

[Hardware reference](HARDWARE.md#english-hardware-summary)
