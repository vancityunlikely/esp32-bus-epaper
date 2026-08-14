#ifndef QUELLOG_TRANSIT_CONFIG_DEFAULTS_H_
#define QUELLOG_TRANSIT_CONFIG_DEFAULTS_H_

#include "transit_config.h"

// 编译期默认配置。改这里即可切换城市/线路/天气位置（运行时 NVS 会覆盖）。
// 以下默认值以「深圳·金地一路」为示例，请替换为你所在城市与站点。
//
// 如何获取这些参数，见仓库根目录 CONFIG.md。
inline TransitConfig BuildDefaultTransitConfig() {
    TransitConfig config;
    config.provider = "chelaile";
    config.city_id = "014";   // 车来了·深圳

    // 线路 / 站点 / 站序 / 显示名 / 方向 / 下一站 / 终点
    config.directions = {
        {"0755-00260-0", "0755-4143", 23, "26",   "东行", "沙尾村",   "福田口岸"},
        {"0755-00260-1", "0755-4143", 11, "26",   "西行", "上沙村②", "桃源村"},
        {"0755168021154", "0755-4143", 5, "M103", "东行", "沙尾村",   "下沙总站"},
        {"0755168021154", "0755-4143", 34, "M103", "西行", "沙嘴",     "下沙总站"},
    };

    // 天气位置（经纬度）与时区
    config.latitude = 22.522966;
    config.longitude = 114.032806;
    config.timezone = "Asia/Shanghai";
    config.tz_posix = "CST-8";
    return config;
}

#endif  // QUELLOG_TRANSIT_CONFIG_DEFAULTS_H_
