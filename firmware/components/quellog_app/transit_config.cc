#include "transit_config.h"

#include <cJSON.h>

#include "settings.h"
#include "transit_config_defaults.h"

namespace {

constexpr char kNamespace[] = "transit";
constexpr char kConfigKey[] = "config";

std::string GetJsonString(cJSON* object, const char* name, const std::string& fallback) {
    cJSON* item = cJSON_IsObject(object) ? cJSON_GetObjectItemCaseSensitive(object, name) : nullptr;
    return cJSON_IsString(item) && item->valuestring != nullptr ? item->valuestring : fallback;
}

double GetJsonDouble(cJSON* object, const char* name, double fallback) {
    cJSON* item = cJSON_IsObject(object) ? cJSON_GetObjectItemCaseSensitive(object, name) : nullptr;
    return cJSON_IsNumber(item) ? item->valuedouble : fallback;
}

int GetJsonInt(cJSON* object, const char* name, int fallback) {
    cJSON* item = cJSON_IsObject(object) ? cJSON_GetObjectItemCaseSensitive(object, name) : nullptr;
    return cJSON_IsNumber(item) ? item->valueint : fallback;
}

}  // namespace

std::string SerializeTransitConfig(const TransitConfig& config) {
    cJSON* root = cJSON_CreateObject();
    if (root == nullptr) {
        return {};
    }
    cJSON_AddStringToObject(root, "provider", config.provider.c_str());
    cJSON_AddStringToObject(root, "city_id", config.city_id.c_str());
    cJSON_AddNumberToObject(root, "latitude", config.latitude);
    cJSON_AddNumberToObject(root, "longitude", config.longitude);
    cJSON_AddStringToObject(root, "timezone", config.timezone.c_str());
    cJSON_AddStringToObject(root, "tz_posix", config.tz_posix.c_str());

    cJSON* directions = cJSON_AddArrayToObject(root, "directions");
    for (const auto& direction : config.directions) {
        cJSON* item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "line_id", direction.line_id.c_str());
        cJSON_AddStringToObject(item, "station_id", direction.station_id.c_str());
        cJSON_AddNumberToObject(item, "target_order", direction.target_order);
        cJSON_AddStringToObject(item, "route", direction.route.c_str());
        cJSON_AddStringToObject(item, "direction_label", direction.direction_label.c_str());
        cJSON_AddStringToObject(item, "next_stop", direction.next_stop.c_str());
        cJSON_AddStringToObject(item, "destination", direction.destination.c_str());
        cJSON_AddItemToArray(directions, item);
    }

    char* printed = cJSON_PrintUnformatted(root);
    std::string result = printed == nullptr ? "" : printed;
    if (printed != nullptr) {
        cJSON_free(printed);
    }
    cJSON_Delete(root);
    return result;
}

bool ParseTransitConfig(const std::string& json, TransitConfig* config) {
    if (config == nullptr || json.empty()) {
        return false;
    }
    cJSON* root = cJSON_Parse(json.c_str());
    if (root == nullptr) {
        return false;
    }

    config->provider = GetJsonString(root, "provider", config->provider);
    config->city_id = GetJsonString(root, "city_id", config->city_id);
    config->latitude = GetJsonDouble(root, "latitude", config->latitude);
    config->longitude = GetJsonDouble(root, "longitude", config->longitude);
    config->timezone = GetJsonString(root, "timezone", config->timezone);
    config->tz_posix = GetJsonString(root, "tz_posix", config->tz_posix);

    cJSON* directions = cJSON_GetObjectItemCaseSensitive(root, "directions");
    if (cJSON_IsArray(directions)) {
        config->directions.clear();
        cJSON* item = nullptr;
        cJSON_ArrayForEach(item, directions) {
            if (!cJSON_IsObject(item)) {
                continue;
            }
            TransitDirectionConfig direction;
            direction.line_id = GetJsonString(item, "line_id", "");
            direction.station_id = GetJsonString(item, "station_id", "");
            direction.target_order = GetJsonInt(item, "target_order", 0);
            direction.route = GetJsonString(item, "route", "");
            direction.direction_label = GetJsonString(item, "direction_label", "");
            direction.next_stop = GetJsonString(item, "next_stop", "");
            direction.destination = GetJsonString(item, "destination", "");
            config->directions.push_back(std::move(direction));
        }
    }

    cJSON_Delete(root);
    return true;
}

std::string BuildLineStationQuery(const TransitConfig& config) {
    std::string query;
    for (size_t index = 0; index < config.directions.size(); ++index) {
        if (index != 0) {
            query.push_back(';');
        }
        const TransitDirectionConfig& direction = config.directions[index];
        query += direction.line_id;
        query.push_back(',');
        query += direction.station_id;
        query += ",,";
        query += std::to_string(direction.target_order);
    }
    return query;
}

TransitConfig LoadTransitConfig() {
    TransitConfig config = BuildDefaultTransitConfig();
    Settings settings(kNamespace, false);
    const std::string payload = settings.GetString(kConfigKey, "");
    if (!payload.empty()) {
        ParseTransitConfig(payload, &config);
    }
    return config;
}

void SaveTransitConfig(const TransitConfig& config) {
    Settings settings(kNamespace, true);
    settings.SetString(kConfigKey, SerializeTransitConfig(config));
}
