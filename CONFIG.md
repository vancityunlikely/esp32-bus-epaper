# 配置说明

本固件的所有「城市 / 线路 / 站点 / 天气位置 / 时区」都由一个 `TransitConfig` 结构统一管理，不再写死在代码里。

配置分两层：

1. **编译期默认值** —— `firmware/components/quellog_app/include/transit_config_defaults.h`
2. **运行时覆盖** —— 写入 NVS（命名空间 `transit`，键 `config`，值为 JSON），调用 `SaveTransitConfig()` 即可

读取时先取默认值，再用 NVS 里的 JSON 逐字段覆盖。改城市只需改默认值头文件并重新烧录，或用 NVS 覆盖而无需重编译。

## 字段说明

`TransitConfig`（见 `transit_config.h`）：

| 字段 | 含义 | 示例（深圳） |
| --- | --- | --- |
| `provider` | 数据源标识，当前仅支持 `"chelaile"`（车来了） | `chelaile` |
| `city_id` | 车来了城市码 | `014` |
| `directions[]` | 要显示的线路方向列表，见下 | — |
| `latitude` / `longitude` | 天气定位经纬度（Open‑Meteo） | `22.522966` / `114.032806` |
| `timezone` | Open‑Meteo 请求时区 | `Asia/Shanghai` |
| `tz_posix` | POSIX 时区（本地时间显示） | `CST-8` |

`TransitDirectionConfig`（`directions[]` 中的每一项）：

| 字段 | 含义 | 示例 |
| --- | --- | --- |
| `line_id` | 车来了线路 ID（含城市区号前缀，末尾 `-0`/`-1` 表方向） | `0755-00260-0` |
| `station_id` | 站点 ID（车来了站点编号） | `0755-4143` |
| `target_order` | 站序（环线两次经过同一站时，用不同站序区分方向） | `23` |
| `route` | 屏幕显示的线路名 | `26` |
| `direction_label` | 方向标签 | `东行` |
| `next_stop` | 下一站名 | `沙尾村` |
| `destination` | 终点站名 | `福田口岸` |

## 如何获取这些参数

`city_id`、`line_id`、`station_id`、`target_order` 是「车来了」小程序/App 请求公交数据时使用的内部参数。通用做法：

1. 手机进入车来了小程序，定位到你要显示的车站与线路
2. 抓包（如 Charles / mitmproxy），找到请求 `line!encryptedTsfRealInfos.action`
3. 从该请求的 query 参数里读出：
   - `cityId` → `city_id`
   - `lineStn` → 形如 `lineId,stationId,,targetOrder;...` 的查询串，逐项拆成 `directions[]`

`route`、`direction_label`、`next_stop`、`destination` 是屏幕上的展示文案，可自由填写（如线路名、东行/西行、下一站、终点）。

> 注意：车来了接口并非公开、稳定的官方 API，若上游调整签名、加密或访问策略，需同步更新 `dashboard_data_provider.cc`。

## lineStn 生成规则

固件会自动由 `directions[]` 生成 `lineStn` 查询串（见 `BuildLineStationQuery`）：

```
lineId,stationId,,targetOrder;lineId,stationId,,targetOrder;...
```

即每一项形如 `0755-00260-0,0755-4143,,23`，多项之间用 `;` 连接，中间的空字段固定保留。

## 天气位置

`latitude` / `longitude` 直接用你所在位置的经纬度（Open‑Meteo 免费，无需 API key）。

`timezone` 用 IANA 时区名（如 `Asia/Shanghai`、`Asia/Hong_Kong`、`Asia/Tokyo`、`America/New_York`）。
`tz_posix` 用 POSIX TZ 表示（如 `CST-8`、`JST-9`、`EST5EDT`），用于把设备本地时间换算到正确时区。

## NVS 覆盖示例

在固件内调用（设备联网进入「设置」页后，网页上可直接编辑，无需写代码）：

```cpp
TransitConfig config = BuildDefaultTransitConfig();
config.city_id = "001";                 // 换成北京
config.directions = {
    {"010-xxxxx-0", "010-yyyy", 12, "1", "上行", "下一站", "终点"},
};
config.latitude = 39.9042;
config.longitude = 116.4074;
config.timezone = "Asia/Shanghai";
config.tz_posix = "CST-8";
SaveTransitConfig(config);
```

保存后下次刷新即生效。
