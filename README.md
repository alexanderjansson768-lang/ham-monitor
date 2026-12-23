# 干腌火腿存储环境监测系统（ESP32 + 安卓 App）

一套低成本、可落地的 **干腌火腿窖房温湿度监测与自动控制系统**，支持：
- **实时温湿度监测**（SHT30 / SHT40 高湿耐盐雾探头）
- **0.96 寸 OLED 现场显示**（温湿度、IP 地址、继电器状态、报警信息）
- **3 路继电器自动回差控制**（除湿机 / 加湿器 / 排风扇，带最短启停保护防止烧压缩机）
- **超限声光报警 + App 一键静音**
- **手机端 App**：工艺阶段预设、趋势曲线图、自动/手动切换、演示模式（没买硬件也能先体验）

---

## 目录结构

- `firmware/ham_monitor_esp32/ham_monitor_esp32.ino` — ESP32 Arduino 固件
- `app/` — 移动端 App 前端（可直接在浏览器打开，也可打包成 `.apk`）
- `.github/workflows/build-apk.yml` — GitHub Actions 云端自动打包安卓 `.apk` 配置

---

## 一、ESP32 接线表

| 模块 | 模块引脚 | ESP32 引脚 | 说明 |
| :--- | :--- | :--- | :--- |
| SHT30 / SHT40 | VCC / GND | `3.3V` / `GND` | I2C 地址 `0x44` |
| SHT30 / SHT40 | SDA / SCL | `GPIO 21` / `GPIO 22` | 与 OLED 共用 |
| 0.96 寸 OLED | VCC / GND | `3.3V` / `GND` | I2C 地址 `0x3C` |
| 0.96 寸 OLED | SDA / SCL | `GPIO 21` / `GPIO 22` | 与传感器并联 |
| 4 路 5V 继电器 | VCC / GND | `5V (VIN)` / `GND` | 带光耦隔离 |
| 继电器 IN1 | IN1 | `GPIO 25` | 除湿机 |
| 继电器 IN2 | IN2 | `GPIO 26` | 加湿器 |
| 继电器 IN3 | IN3 | `GPIO 27` | 排风扇 |
| 有源蜂鸣器 | VCC / GND / I/O | `3.3V` / `GND` / `GPIO 32` | 超限报警 |

---

## 二、烧录 ESP32 固件

1. 安装 **Arduino IDE**，在 Settings 中添加 ESP32 开发板源：`https://espressif.github.io/arduino-esp32/package_esp32_index.json`
2. 在 Library Manager 安装：`Adafruit SHT31 Library`（SHT40 换装 `Adafruit SHT4x Library` 并把 `USE_SHT40` 改为 `1`）、`Adafruit SSD1306`、`Adafruit GFX Library`、`ArduinoJson`
3. 修改 `WIFI_SSID` 和 `WIFI_PASS`（仅支持 2.4GHz Wi-Fi）
4. 选择开发板 `ESP32 Dev Module` 及对应端口，点击上传

---

## 三、体验 App 与打包成 `.apk`

### 1. 先直接体验（免硬件）
用浏览器直接打开 `app/index.html`（默认开启**演示模式**，带实时模拟温湿度曲线、报警、开关控制和阶段预设）。

### 2. 云端一键生成 `.apk`（无需在 Mac 上装 Android Studio）
1. 在 GitHub 新建一个仓库（例如 `ham-monitor`）。
2. 把本目录所有文件上传（或 `git push`）到该仓库的 `main` 分支。
3. 打开仓库顶部的 **Actions** 页面，等待 **`Build Android APK`** 跑完（约 3~5 分钟）。
4. 点进该次构建，在底部 **Artifacts** 下载 `ham-monitor-debug-apk`，解压即可得到 `app-debug.apk`，传到安卓手机直接安装。

> 已在 `capacitor.config.json` 和 `build-apk.yml` 中开启明文 HTTP 访问（`usesCleartextTraffic="true"`），保证 App 能正常连接局域网里的 `http://ham-monitor.local` 或 `http://192.168.x.x`。
