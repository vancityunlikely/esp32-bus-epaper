#ifndef QUELLOG_TRANSIT_CONFIG_H_
#define QUELLOG_TRANSIT_CONFIG_H_

#include <string>
#include <vector>

// 单个方向的公交线路配置（对应车来了 lineStn 查询中的一项）
struct TransitDirectionConfig {
    std::string line_id;          // 车来了线路ID，如 "0755-00260-0"
    std::string station_id;       // 站点ID，如 "0755-4143"
    int         target_order = 0; // 站序（环线两次经过同一站时，用站序区分方向）
    std::string route;            // 显示线路名，如 "26"
    std::string direction_label;  // 方向标签，如 "东行"
    std::string next_stop;        // 下一站，如 "沙尾村"
    std::string destination;      // 终点站，如 "福田口岸"
};

// 公交屏的完整可配置项。
// 编译期默认值见 transit_config_defaults.h；运行时可通过 NVS 覆盖（见 SaveTransitConfig）。
struct TransitConfig {
    std::string provider = "chelaile";      // 数据源标识，当前仅支持 "chelaile"（车来了）
    std::string city_id;                    // 车来了城市码，如深圳 "014"、北京 "001"
    std::vector<TransitDirectionConfig> directions;

    // 天气（Open-Meteo）
    double latitude = 0.0;
    double longitude = 0.0;
    std::string timezone = "Asia/Shanghai"; // Open-Meteo 请求时区
    std::string tz_posix = "CST-8";         // POSIX 时区（用于本地时间显示）
};

// 从 NVS 读取配置；无记录时返回编译期默认值。
TransitConfig LoadTransitConfig();
// 将配置写入 NVS（运行时覆盖）。
void SaveTransitConfig(const TransitConfig& config);
// 由 directions 生成车来了 lineStn 查询串："lineId,stationId,,order;..."。
std::string BuildLineStationQuery(const TransitConfig& config);
// 序列化为 JSON / 从 JSON 解析（供网页设置与 NVS 读写复用）。
std::string SerializeTransitConfig(const TransitConfig& config);
bool ParseTransitConfig(const std::string& json, TransitConfig* config);

#endif  // QUELLOG_TRANSIT_CONFIG_H_
