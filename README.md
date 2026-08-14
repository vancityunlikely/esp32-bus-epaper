# 墨水屏公交到站显示（普适版）

低功耗、常显的墨水屏公交到站摆件：设备连上家中 Wi‑Fi 后，直接查询公交到站与天气并定时刷新显示，不需要 NAS、云服务器或自建服务持续运行。

本项目是从 [泉流迹 Quellog](https://github.com/) 的 `note4-transit`（深圳·金地一路公交屏固件）派生而来，核心改动是**把深圳/单站点的硬编码全部抽离为可配置项**，从而适配任意城市、任意站点、任意线路与天气位置。公交数据源沿用「车来了」接口。

## 硬件

- 主板：Zectrix Note 4（ESP32‑S3，400×300 墨水屏，SSD2683）
- 其他板卡可通过 `firmware/components/quellog_board/boards/` 增加

## 屏幕内容

- 大号当前时间，右侧日期与星期几
- 当前位置天气图标、温度与电池百分比
- 每条配置线路的「下一站 / 终点」与最多三趟车的预计到站分钟数

## 关键特性

- 每天 07:00–19:59 每 15 分钟自动刷新，夜间低功耗待机，墨水屏保留最后画面
- 短按确认键可立即联网刷新（夜间也有效）
- 网络/数据源不可用时保留上次成功数据
- 配置可热更新：编译期默认值 + 网页在线编辑（写入 NVS）

## 目录结构

```
esp32-bus-epaper/
├── firmware/                        # ESP-IDF 固件
│   ├── components/
│   │   ├── quellog_app/             # 应用逻辑（含 transit_config 配置模块、公交/天气数据源）
│   │   ├── quellog_board/           # 板级抽象（Zectrix Note 4）
│   │   ├── quellog_display/         # LVGL 显示 + 思源黑体中文字体
│   │   ├── quellog_storage/         # NVS 设置封装
│   │   ├── quellog_ui/              # UI 页面
│   │   └── quellog_wifi/            # WiFi 配网
│   └── main/
├── device-config-web/               # AP 配网 / 设置网页（构建时打包进固件）
└── CONFIG.md                        # 城市/线路/天气配置说明（必读）
```

## 快速开始

### 1. 配置你的城市与站点

编辑 `firmware/components/quellog_app/include/transit_config_defaults.h`，填入你的城市码、线路、站点、经纬度与时区。**具体字段含义与获取方法见 [CONFIG.md](CONFIG.md)**。

### 2. 构建

需要 ESP‑IDF 5.5.x 与 Node.js：

```bash
cd firmware
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/cu.usbmodem* flash monitor
```

或用仓库自带的构建脚本：

```bash
cd firmware
./build.sh
```

构建会先编译 `device-config-web`（需 npm/pnpm），再编译固件。

### 3. 首次配网

1. 手机连接设备创建的 `Quellog-XXXX` 开放热点，浏览器打开 `http://192.168.4.1`
2. 选择家中 Wi‑Fi 并输入密码，保存后设备自动联网刷新

## 在线配置

设备连上家中 Wi‑Fi 后，在设备上进入「设置」页，设备会启动局域网网页服务；用手机或电脑浏览器访问设备 IP，即可在线修改城市码、经纬度、时区与线路列表。保存后写入 NVS，下次刷新（或按设备确认键）即生效，无需重新烧录固件。

## 发版

打一个与固件版本号一致的 tag 并推送，GitHub Actions 会自动构建并发布 Release：

```bash
git tag v0.2.0
git push origin v0.2.0
```

版本号在 `firmware/CMakeLists.txt` 的 `PROJECT_VER`；tag 必须是 `v<版本号>`（如 `v0.2.0`），否则构建会失败。产物会挂到该 tag 的 GitHub Release 上（含 `merged-binary.bin` 与 zip 包）。

## 泛化说明

相比原项目，本版做了如下泛化：

| 原硬编码 | 现状 |
| --- | --- |
| 车来了城市码 `014`（深圳） | `TransitConfig.city_id`，可配置 |
| `lineStn` 查询串（26/M103 深圳） | 由 `TransitConfig.directions` 自动生成 |
| 4 个方向「下一站/终点」标签 | 来自配置，UI 不再硬编码 |
| 天气经纬度 / 时区（深圳/CST-8） | `TransitConfig.latitude/longitude/timezone/tz_posix` |
| 默认设备别名「金地一路公交屏」 | 「公交屏」 |

配置的读取顺序：`transit_config_defaults.h`（编译期默认）→ NVS（运行时覆盖）。NVS 覆盖接口见 `transit_config.h` 中的 `SaveTransitConfig`。

## 数据源说明

公交数据由设备直接访问「车来了」接口，天气由 Open‑Meteo 提供。车来了接口并非公开、稳定的官方 API，若上游调整签名、加密或访问策略，固件需同步更新（相关代码集中在 `dashboard_data_provider.cc`）。

## 许可证

本项目沿用 MIT 许可证，第三方版权与许可声明见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
