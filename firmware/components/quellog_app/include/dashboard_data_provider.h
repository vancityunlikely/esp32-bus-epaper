#ifndef QUELLOG_DASHBOARD_DATA_PROVIDER_H_
#define QUELLOG_DASHBOARD_DATA_PROVIDER_H_

#include "app_context.h"
#include "transit_config.h"

#include <vector>

struct DashboardLoadResult {
    DashboardData data;
    bool success = false;
    std::string status_message;
};

// 由配置生成用于展示的方向列表（含线路名/方向/下一站/终点，到达时间留空）。
// 供首屏预填与数据源共用，保证无网络时也能显示配置好的线路标签。
std::vector<TransitDirection> BuildTransitDirections(const TransitConfig& config);

// 从车来了与 Open-Meteo 同步公交到站和天气，并保留末次成功数据作为离线兜底。
DashboardLoadResult LoadDashboardData(DashboardPeriod period);

#endif  // QUELLOG_DASHBOARD_DATA_PROVIDER_H_
