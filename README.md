# esp32c6-fish

基于 **微雪 Waveshare ESP32-C6-LCD-1.3** 开发板的 ASCII 字符鱼缸项目。
板载 1.3 寸 240×240 ST7789 SPI LCD 显示两条小鱼、水草、泡泡和鱼食；
手机或电脑通过 Wi-Fi 打开网页，可以投喂、召回和放入小鱼。

项目由 `esp32s3-fish` 移植而来：屏幕驱动改为 ST7789，分辨率改为 240×240，
移除了触摸配网，改为“默认 Wi-Fi 直连 + 失败后热点配网”。

---

## 1. 硬件清单

| 硬件 | 数量 | 说明 |
| --- | --- | --- |
| 微雪 `ESP32-C6-LCD-1.3` 开发板 | 1 块 | 板载 ESP32-C6、1.3 寸 240×240 ST7789 LCD、USB Type-C、BOOT/RESET 按键 |
| USB Type-C 数据线 | 1 根 | 必须支持数据传输，不能只用充电线 |
| 2.4GHz Wi-Fi 路由器或手机热点 | 1 个 | ESP32-C6 只支持 2.4GHz Wi-Fi，不支持 5GHz |
| 手机或电脑浏览器 | 1 台 | 用于访问设备网页、投喂和召回小鱼 |
| 5V USB 电源/充电宝（可选） | 1 个 | 脱机运行时供电 |

> 屏幕、背光、USB 串口都在开发板上，**不需要外接屏幕，也不需要杜邦线飞线**。
> 下表中的引脚关系用于核对原理图或修改代码。

---

## 2. 引脚关系

本项目使用微雪 `ESP32-C6-LCD-1.3` 板载 LCD，引脚在 `src/main.cpp` 顶部集中定义：

| 功能 | ESP32-C6 GPIO | 宏定义 | 说明 |
| --- | --- | --- | --- |
| LCD `SCL` / `SCK` | `GPIO7` | `PIN_TFT_SCLK` | SPI 时钟 |
| LCD `SDA` / `MOSI` | `GPIO6` | `PIN_TFT_MOSI` | SPI 数据输出 |
| LCD `CS` | `GPIO14` | `PIN_TFT_CS` | 片选，低电平有效 |
| LCD `DC` / `A0` | `GPIO15` | `PIN_TFT_DC` | 数据/命令选择 |
| LCD `RES` / `RST` | `GPIO21` | `PIN_TFT_RST` | 屏幕复位 |
| LCD `BL` | `GPIO22` | `PIN_TFT_BL` | 背光控制，高电平点亮 |
| LCD `MISO` | 不接 | `PIN_TFT_MISO = -1` | ST7789 只写，不需要 MISO |
| 板载 BOOT 按键 | `GPIO9` | `PIN_BOOT_BTN` | 按下一次等于网页端“投喂” |

注意事项：

- `GPIO12` / `GPIO13` 是 USB D-/D+，不要占用。
- `GPIO9` 同时是 BOOT 按键，下载固件时按住 BOOT 再点 RESET 可进入下载模式。
- 屏幕背光由 `GPIO22` 经板载 MOS 管控制，代码启动时会拉高 `GPIO22`。
- 本项目只使用上表引脚，其余排针 GPIO 未使用。

---

## 3. 代码依赖与运行配置

### 3.1 软件环境

- [Visual Studio Code](https://code.visualstudio.com/) + PlatformIO IDE 插件，或 PlatformIO Core CLI
- Python 3（PlatformIO 自带依赖管理）
- macOS / Windows / Linux 均可

### 3.2 依赖库

`platformio.ini` 中已声明以下依赖，首次编译会自动下载：

| 依赖 | 用途 |
| --- | --- |
| `adafruit/Adafruit ST7735 and ST7789 Library` | ST7789 屏幕驱动 |
| `adafruit/Adafruit GFX Library` | 基础图形、字体、画布 |
| `olikraus/U8g2_for_Adafruit_GFX` | 中文 GB2312 点阵字体 |

平台配置：

- 开发板：`esp32-c6-devkitc-1`
- 框架：Arduino
- 平台：`pioarduino` 的 ESP32-C6 Arduino 3.x 支持包
- 分区表：`huge_app.csv`（Arduino + Wi-Fi + WebServer 超过默认 1.25MB 分区）
- USB 配置：`ARDUINO_USB_MODE=1`、`ARDUINO_USB_CDC_ON_BOOT=1`
- 串口波特率：`115200`
- 上传波特率：`460800`

如果国内下载平台包较慢，`platformio.ini` 中已经使用 `ghfast.top` 镜像；
网络环境变化时可替换为官方地址或你自己的镜像。

### 3.3 编译

在项目目录执行：

```bash
cd ../PlatformIO/Projects/esp32c6-fish
pio run
```

首次编译需要下载平台、框架和工具链，时间会比较长。编译成功后会生成：

```text
.pio/build/esp32-c6-devkitc-1/firmware.bin
```

### 3.4 上传固件

先查看串口设备：

```bash
pio device list
```

macOS 常见端口是 `/dev/cu.usbmodem1101`，Windows 是 `COMx`。上传：

```bash
pio run -t upload --upload-port /dev/cu.usbmodem1101
```

如果上传失败或提示无法进入下载模式：

1. 按住板载 **BOOT** 键；
2. 点一下 **RESET/EN** 键；
3. 松开 BOOT；
4. 重新执行上传命令。

### 3.5 查看串口日志

```bash
pio device monitor -b 115200
```

上传前请先关闭串口监视器，否则会出现端口被占用：

```text
Could not open /dev/cu.usbmodem1101: Resource temporarily unavailable
```

### 3.6 清理与擦除

```bash
# 清理编译产物
pio run -t clean

# 擦除整片 Flash（会清除固件和已保存的 Wi-Fi）
pio run -t erase
```

> `erase` 后需要重新上传固件；已保存的 Wi-Fi 也会被清除。

---

## 4. Wi-Fi 配置怎么改

### 4.1 默认直连

首次上电（NVS 中没有保存记录）时，设备会直接连接：

| 项目 | 默认值 |
| --- | --- |
| SSID | `wifi` |
| 密码 | `密码` |

对应 `src/main.cpp` 顶部：

```cpp
#define DEFAULT_WIFI_SSID "xxxx"
#define DEFAULT_WIFI_PASS "xxxxx"
```

修改这两个宏，重新编译并上传即可更换默认网络。

### 4.2 热点配网

默认网络连接失败时，设备会自动开启配网热点：

| 项目 | 默认值 |
| --- | --- |
| 热点名称 | `FishTank-C6` |
| 热点密码 | `12345678` |
| 配网地址 | `http://192.168.4.1` |

对应宏：

```cpp
#define PROVISION_AP_SSID "FishTank-C6"
#define PROVISION_AP_PASS "12345678"
```

手机连接 `FishTank-C6` 后，浏览器打开 `http://192.168.4.1`，
在网页中选择 Wi-Fi、输入密码并点击“连接”。连接成功后：

- 账号密码保存到 NVS；
- 自动启动鱼缸；
- 配网热点约 15 秒后关闭；
- 屏幕顶部显示设备在局域网中的网页地址。

### 4.3 连接优先级

设备启动时的连接顺序：

1. 读取 NVS 中保存的 Wi-Fi；
2. 有保存记录则优先连接保存的网络；
3. 保存的网络失败时，回退尝试默认 `xxxx`；
4. 仍然失败则进入 `FishTank-C6` 热点配网。

### 4.4 更换网络

设备**未连接 Wi-Fi** 时，网页会自动弹出配网面板；点击面板中的“切换网络”
会清除 NVS 中保存的 Wi-Fi，并重新开启 `FishTank-C6` 热点。

设备**已经联网**时，页面上的“⚙️ Wi-Fi 设置”按钮会隐藏。此时可以：

- 在浏览器直接访问 `http://设备IP/forget`，清除保存的 Wi-Fi 并重新进入配网；
- 或执行 `pio run -t erase` 擦除整片 Flash，恢复首次上电状态。

清除后按 4.2 的步骤重新配网。

### 4.5 注意事项

- ESP32-C6 只支持 **2.4GHz** Wi-Fi，5GHz 网络无法连接。
- SSID 和密码不要包含多余空格。
- 设备连接成功后，请使用屏幕顶部显示的 `http://设备IP` 访问，
  不要继续使用 `192.168.4.1`（热点关闭后该地址不可用）。

---

## 5. 屏幕方向怎么设置

屏幕初始化在 `src/main.cpp` 的 `setup()` 中：

```cpp
tft.init(240, 240);
tft.setSPISpeed(TFT_SPI_HZ);
tft.setRotation(2);   // 当前：旋转 180 度
```

`setRotation()` 取值：

| 取值 | 效果 | 适用场景 |
| --- | --- | --- |
| `0` | 0° | 屏幕正装，画面与默认方向一致 |
| `1` | 90° | 横屏方向之一 |
| `2` | 180° | 当前默认，屏幕倒装时使用 |
| `3` | 270° | 横屏方向之一 |

因为这块屏是 240×240 正方形，`0/2` 和 `1/3` 的像素尺寸相同，
区别主要是画面坐标原点和旋转方向。

- 画面上下颠倒：把 `2` 改成 `0`；
- 画面旋转 90°：尝试 `1` 或 `3`；
- 修改后重新编译、上传。

---

## 6. 网页访问和控制

### 6.1 访问步骤

1. 手机/电脑连接与设备相同的 2.4GHz Wi-Fi；
2. 看设备屏幕顶部显示的 `网页地址: http://设备IP`；
3. 浏览器打开该地址；
4. 页面会显示网页鱼缸、两条鱼的状态和控制按钮。

如果设备还没连上 Wi-Fi：

1. 手机连接热点 `FishTank-C6`，密码 `12345678`；
2. 浏览器打开 `http://192.168.4.1`；
3. 在配网弹窗中选择 Wi-Fi 并输入密码；
4. 连接成功后使用屏幕显示的新 IP 访问。

### 6.2 页面按钮

| 按钮 | 作用 |
| --- | --- |
| `🍤 投喂` | 从水面撒下黄色鱼食，两条鱼共享 |
| `🌊 放入1` | 蓝色小鱼从网页鱼缸游回硬件屏幕 |
| `🌊 放入2` | 橙色小鱼从网页鱼缸游回硬件屏幕 |
| `🎣 召回1` | 蓝色小鱼从硬件屏幕游出，进入网页鱼缸 |
| `🎣 召回2` | 橙色小鱼从硬件屏幕游出，进入网页鱼缸 |
| `⚙️ Wi-Fi 设置` | 未联网时显示，用于扫描 Wi-Fi、连接新网络、切换网络 |

板载 **BOOT** 按键（`GPIO9`）按下一次，效果等同于网页端“投喂”。

### 6.3 HTTP 接口

设备内置 WebServer，主要接口如下：

| 接口 | 方法 | 作用 |
| --- | --- | --- |
| `/` | GET | 返回鱼缸控制页面 |
| `/status` | GET | 返回两条鱼位置、Wi-Fi 状态和 IP |
| `/scan` | GET | 扫描附近 Wi-Fi，返回 JSON |
| `/connect?ssid=...&pass=...` | GET | 连接指定 Wi-Fi 并保存 |
| `/forget` | GET | 清除已保存 Wi-Fi，重新开启配网热点 |
| `/feed` | GET | 投喂鱼食 |
| `/release1` | GET | 放入蓝色小鱼到硬件屏幕 |
| `/release2` | GET | 放入橙色小鱼到硬件屏幕 |
| `/recall1` | GET | 召回蓝色小鱼到网页 |
| `/recall2` | GET | 召回橙色小鱼到网页 |

`/status` 主要字段：

| 字段 | 说明 |
| --- | --- |
| `loc1` / `loc2` | 蓝鱼/橙鱼位置：`0=在屏幕`、`1=游出中`、`2=在网页`、`3=游入中` |
| `staConnected` | 是否已连接路由器 |
| `ssid` | 当前连接的 Wi-Fi 名称 |
| `ip` | 设备在局域网中的 IP |
| `apMode` | 是否处于配网模式 |
| `apActive` | 配网热点是否开启 |
| `apIp` | 配网热点 IP，通常是 `192.168.4.1` |
| `connecting` | 是否正在连接 Wi-Fi |

---

## 7. 显示与性能说明

- 小鱼和水草使用 ASCII 字符绘制，字符背景为洋红键色 `0xF81F`，
  写入屏幕时按透明处理，因此只有字符本身发光，没有黑色矩形底块。
- 中文字库使用 `U8g2_for_Adafruit_GFX` 的 GB2312 点阵字体：
  - `u8g2_font_wqy12_t_gb2312`：状态栏、配网提示；
  - `u8g2_font_wqy16_t_gb2312`：开机和连接状态。
- 两条小鱼按 `9:10` 最近邻缩放，整体为原尺寸 90%；
  巡游、抢食、游入、游出速度统一乘以 `FISH_SPEED_SCALE`（当前 `0.80`）。
- 脏矩形尺寸使用运行时计算的 `fishScaledW` / `fishScaledH`，
  会随小鱼放大自动同步，不需要单独修改。
- 画面采用“脏矩形 + 离屏合成”：只把变化区域在 `rectCanvas` 中重新合成，
  再一次性写入屏幕，避免先擦黑再重绘造成整屏闪烁。
- SPI 时钟默认 `60MHz`（`TFT_SPI_HZ`）。如果个别屏幕出现花点或颜色异常，
  可把 `TFT_SPI_HZ` 改回 `40000000`。
- 开机自检 `TFT_SELF_TEST` 默认 `0`。怀疑屏幕或接线问题时临时改为 `1`，
  可看到红、绿、蓝全屏闪烁。

---

## 8. 常见问题

### 屏幕不亮

- 确认 USB 线支持数据传输且供电正常；
- 确认 `GPIO22` 背光控制已拉高；
- 把 `TFT_SELF_TEST` 改为 `1`，看是否有红绿蓝自检画面；
- 如果只有背光没有画面，检查 `GPIO6/7/14/15/21` 是否与原理图一致。

### 屏幕亮但画面方向不对

- 上下颠倒：`tft.setRotation(2)` 改为 `0`；
- 旋转 90°：尝试 `1` 或 `3`。

### 上传失败

- 关闭串口监视器，避免端口被占用；
- 按住 BOOT 再点 RESET，进入下载模式后重试；
- 用 `pio device list` 确认端口号；
- macOS 使用 `/dev/cu.usbmodem*`，不要使用 `/dev/tty.*`。

### Wi-Fi 连不上

- 确认路由器是 2.4GHz；
- 确认 SSID/密码没有多余空格；
- 等待设备进入 `FishTank-C6` 热点后重新配网；
- 网页“切换网络”或 `pio run -t erase` 可清除旧记录。

### 网页打不开

- 手机必须和设备连接同一路由器；
- 使用屏幕顶部显示的设备 IP，而不是 `192.168.4.1`；
- 强制刷新浏览器，避免缓存旧页面；
- 确认设备屏幕没有停留在“Wi-Fi 配网”界面。

### 网页一直显示“状态同步中”

- 检查设备是否已连接 Wi-Fi；
- 确认手机和设备在同一网段；
- 重新打开页面或强制刷新；
- 查看串口日志中是否有 `HTTP server started.`。

---

## 9. 项目结构

```text
esp32c6-fish/
├── platformio.ini          # 平台、开发板、依赖、分区、编译参数
├── README.md               # 本文档
├── scripts/
│   └── toolchain_path.py   # 把 RISC-V 工具链加入 PATH
└── src/
    └── main.cpp            # 引脚、屏幕、WiFi、鱼缸动画、Web 页面与接口
```

核心配置都在 `src/main.cpp` 顶部：

- `PIN_TFT_*`：屏幕引脚；
- `TFT_SPI_HZ`：SPI 时钟；
- `TFT_SELF_TEST`：开机自检开关；
- `DEFAULT_WIFI_SSID` / `DEFAULT_WIFI_PASS`：默认 Wi-Fi；
- `PROVISION_AP_SSID` / `PROVISION_AP_PASS`：配网热点；
- `FISH_SCALE_NUM` / `FISH_SCALE_DEN`：小鱼缩放比例；
- `FISH_SPEED_SCALE`：小鱼游速倍率。
