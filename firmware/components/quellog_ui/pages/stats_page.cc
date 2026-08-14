#include "stats_page.h"

#include <algorithm>

PageModel StatsPage::BuildModel(const AppContext& context) const {
    PageModel model;
    TransitDashboardModel& dashboard = model.transit_dashboard;
    dashboard.visible = true;
    dashboard.current_time =
        context.dashboard_data_state == DashboardDataState::Loading ? "--:--" : context.dashboard.current_time;
    dashboard.current_date = context.dashboard.current_date;
    dashboard.current_weekday = context.dashboard.current_weekday;
    dashboard.updated_time = context.dashboard.updated_time;
    dashboard.stale = context.dashboard.stale || context.dashboard_data_state == DashboardDataState::Error;
    dashboard.battery_available = context.battery_known;
    dashboard.battery_percent = std::clamp(context.battery_level, 0, 100);
    dashboard.weather_available = context.dashboard.weather.available;
    dashboard.temperature_c = context.dashboard.weather.temperature_c;
    dashboard.weather_code = context.dashboard.weather.weather_code;

    // 方向列表由数据源提供（已从 TransitConfig 填入线路名/方向/下一站/终点）
    for (const TransitDirection& source : context.dashboard.transit_directions) {
        TransitDirectionModel direction;
        direction.route = source.route;
        direction.direction_label = source.direction_label;
        direction.next_stop = source.next_stop;
        direction.destination = source.destination;
        for (const TransitArrival& arrival : source.arrivals) {
            direction.arrivals.push_back({arrival.minutes});
        }
        // 补齐到 3 趟（缺省用 -1 表示暂无）
        while (direction.arrivals.size() < 3) {
            direction.arrivals.push_back({-1});
        }
        if (direction.arrivals.size() > 3) {
            direction.arrivals.resize(3);
        }
        dashboard.directions.push_back(std::move(direction));
    }

    return model;
}
