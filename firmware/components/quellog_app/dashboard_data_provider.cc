#include "dashboard_data_provider.h"

#include <esp_crt_bundle.h>
#include <esp_err.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_sntp.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <mbedtls/aes.h>
#include <mbedtls/base64.h>
#include <mbedtls/md.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

#include <cJSON.h>

#include "settings.h"
#include "transit_config.h"

namespace {

constexpr char kTag[] = "DashboardProvider";
constexpr char kChelaileUrl[] =
    "https://web.chelaile.net.cn/api/bus/line!encryptedTsfRealInfos.action";
constexpr char kAesKey[] = "FF32AE65FBFD19414EAAFF6291A54B42";
constexpr char kSigningSalt[] = "qwihrnbtmj";
constexpr char kCacheNamespace[] = "transit_cache";
constexpr char kCachePayloadKey[] = "payload";
constexpr char kWeatherAtKey[] = "weather_at";
constexpr int kBusTimeoutMs = 20000;
constexpr int kWeatherTimeoutMs = 8000;
constexpr int kWeatherRefreshSeconds = 30 * 60;
constexpr size_t kMaxResponseBytes = 128 * 1024;

constexpr char kChelaileUserAgent[] =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/132.0.0.0 "
    "Safari/537.36 MicroMessenger/7.0.20.1781 MiniProgramEnv/Windows WindowsWechat/WMPF XWEB/18055";

struct HttpResponse {
    bool ok = false;
    int status_code = 0;
    std::string body;
    std::string error;
};

struct QueryParam {
    std::string key;
    std::string value;
};

struct LocalClockText {
    std::string time;
    std::string date;
    std::string weekday;
};

// 本地时区（POSIX TZ），由 LoadDashboardData 从 TransitConfig 写入。
std::string g_tz_posix = "CST-8";

int GetJsonInt(cJSON* object, const char* name, int default_value = 0) {
    if (!cJSON_IsObject(object)) {
        return default_value;
    }
    cJSON* item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsNumber(item) ? item->valueint : default_value;
}

std::string GetJsonString(cJSON* object, const char* name, const std::string& default_value = "") {
    if (!cJSON_IsObject(object)) {
        return default_value;
    }
    cJSON* item = cJSON_GetObjectItemCaseSensitive(object, name);
    if (!cJSON_IsString(item) || item->valuestring == nullptr) {
        return default_value;
    }
    return item->valuestring;
}

void EnsureTimezone() {
    static bool configured = false;
    if (configured) {
        return;
    }
    setenv("TZ", g_tz_posix.c_str(), 1);
    tzset();
    configured = true;
}

bool IsClockValid() {
    EnsureTimezone();
    const time_t now = time(nullptr);
    struct tm local = {};
    return localtime_r(&now, &local) != nullptr && local.tm_year + 1900 >= 2024;
}

void EnsureClock() {
    static bool started = false;
    static bool synchronized = false;
    static bool initial_wait_complete = false;

    EnsureTimezone();
    if (!started) {
        esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
        esp_sntp_setservername(0, const_cast<char*>("ntp.aliyun.com"));
        esp_sntp_init();
        started = true;
    }
    if (synchronized || esp_sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) {
        synchronized = true;
        return;
    }
    if (initial_wait_complete) {
        return;
    }

    initial_wait_complete = true;
    for (int attempt = 0; attempt < 50; ++attempt) {
        if (esp_sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) {
            synchronized = true;
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    ESP_LOGW(kTag, "SNTP sync not completed; using retained clock");
}

LocalClockText FormatLocalClock() {
    EnsureTimezone();
    const time_t now = time(nullptr);
    struct tm local = {};
    if (localtime_r(&now, &local) == nullptr || local.tm_year + 1900 < 2024) {
        return {"--:--", "", ""};
    }

    static constexpr std::array<const char*, 7> kWeekdays = {
        "星期日", "星期一", "星期二", "星期三", "星期四", "星期五", "星期六"};
    char time_buffer[8] = {};
    char date_buffer[24] = {};
    strftime(time_buffer, sizeof(time_buffer), "%H:%M", &local);
    std::snprintf(date_buffer, sizeof(date_buffer), "%d月%d日", local.tm_mon + 1, local.tm_mday);
    return {time_buffer, date_buffer, kWeekdays[static_cast<size_t>(local.tm_wday)]};
}

esp_err_t HttpEventHandler(esp_http_client_event_t* event) {
    auto* response = static_cast<HttpResponse*>(event->user_data);
    if (response == nullptr || event->event_id != HTTP_EVENT_ON_DATA || event->data == nullptr ||
        event->data_len <= 0) {
        return ESP_OK;
    }
    if (response->body.size() + static_cast<size_t>(event->data_len) > kMaxResponseBytes) {
        response->error = "响应数据过大";
        return ESP_FAIL;
    }
    response->body.append(static_cast<const char*>(event->data), static_cast<size_t>(event->data_len));
    return ESP_OK;
}

HttpResponse HttpGet(const std::string& url, bool chelaile_headers, int timeout_ms) {
    HttpResponse response;
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.method = HTTP_METHOD_GET;
    config.timeout_ms = timeout_ms;
    config.event_handler = HttpEventHandler;
    config.user_data = &response;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.disable_auto_redirect = false;

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr) {
        response.error = "HTTP 初始化失败";
        return response;
    }

    esp_http_client_set_header(client, "Accept", "*/*");
    esp_http_client_set_header(client, "Accept-Encoding", "identity");
    if (chelaile_headers) {
        esp_http_client_set_header(client, "User-Agent", kChelaileUserAgent);
        esp_http_client_set_header(client, "xweb_xhr", "1");
        esp_http_client_set_header(client, "Content-Type", "text");
        esp_http_client_set_header(
            client, "Referer", "https://servicewechat.com/wx71d589ea01ce3321/814/page-frame.html");
        esp_http_client_set_header(client, "Accept-Language", "zh-CN,zh;q=0.9");
    }

    const esp_err_t err = esp_http_client_perform(client);
    response.status_code = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    if (err != ESP_OK) {
        if (response.error.empty()) {
            response.error = esp_err_to_name(err);
        }
        ESP_LOGW(kTag, "HTTP failed after %d ms: %s", timeout_ms, response.error.c_str());
        return response;
    }
    if (response.status_code < 200 || response.status_code >= 300) {
        response.error = "HTTP " + std::to_string(response.status_code);
        ESP_LOGW(kTag, "HTTP status failed after %d ms: %d", timeout_ms, response.status_code);
        return response;
    }
    response.ok = true;
    return response;
}

std::string Md5Hex(const std::string& value) {
    const mbedtls_md_info_t* info = mbedtls_md_info_from_type(MBEDTLS_MD_MD5);
    if (info == nullptr) {
        return {};
    }
    unsigned char digest[16] = {};
    if (mbedtls_md(
            info, reinterpret_cast<const unsigned char*>(value.data()), value.size(), digest) != 0) {
        return {};
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string result(32, '0');
    for (size_t index = 0; index < sizeof(digest); ++index) {
        result[index * 2] = kHex[digest[index] >> 4];
        result[index * 2 + 1] = kHex[digest[index] & 0x0f];
    }
    return result;
}

std::string UrlEncode(const std::string& value) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string encoded;
    encoded.reserve(value.size() + 16);
    for (const unsigned char ch : value) {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
            ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            encoded.push_back(static_cast<char>(ch));
            continue;
        }
        encoded.push_back('%');
        encoded.push_back(kHex[ch >> 4]);
        encoded.push_back(kHex[ch & 0x0f]);
    }
    return encoded;
}

std::string BuildWeatherUrl(const TransitConfig& config) {
    const std::string url =
        "https://api.open-meteo.com/v1/forecast?latitude=" + std::to_string(config.latitude) +
        "&longitude=" + std::to_string(config.longitude) +
        "&current=temperature_2m,weather_code&timezone=" + UrlEncode(config.timezone);
    return url;
}

std::string BuildChelaileUrl(const TransitConfig& config) {
    std::vector<QueryParam> params = {
        {"s", "h5"},
        {"wxs", "wx_app"},
        {"sign", "1"},
        {"h5RealData", "1"},
        {"v", "3.11.28"},
        {"src", "weixinapp_cx"},
        {"ctm_mp", "mp_wx"},
        {"vc", "2"},
        {"favoriteGray", "1"},
        {"gpstype", "wgs"},
        {"geo_type", "wgs"},
        {"scene", "1256"},
        {"reqSrc", "2"},
        {"cityId", config.city_id},
        {"localCityId", config.city_id},
        {"lineStn", BuildLineStationQuery(config)},
    };

    std::string signing_text;
    for (size_t index = 0; index < params.size(); ++index) {
        if (index != 0) {
            signing_text.push_back('&');
        }
        signing_text += params[index].key + "=\"" + params[index].value + "\"";
    }
    signing_text += kSigningSalt;
    params.push_back({"cryptoSign", Md5Hex(signing_text)});

    std::string url = std::string(kChelaileUrl) + "?";
    for (size_t index = 0; index < params.size(); ++index) {
        if (index != 0) {
            url.push_back('&');
        }
        url += UrlEncode(params[index].key) + "=" + UrlEncode(params[index].value);
    }
    return url;
}

bool DecryptChelaileEnvelope(
    const std::string& body, std::string* plaintext, std::string* error) {
    if (plaintext == nullptr || error == nullptr) {
        return false;
    }
    const size_t json_start = body.find('{');
    if (json_start == std::string::npos) {
        *error = "公交响应不是 JSON";
        return false;
    }

    cJSON* root = cJSON_Parse(body.c_str() + json_start);
    if (root == nullptr) {
        *error = "公交响应 JSON 无效";
        return false;
    }
    cJSON* jsonr = cJSON_GetObjectItemCaseSensitive(root, "jsonr");
    cJSON* data = cJSON_IsObject(jsonr) ? cJSON_GetObjectItemCaseSensitive(jsonr, "data") : jsonr;
    if (!cJSON_IsObject(data)) {
        data = jsonr;
    }
    cJSON* encrypted = cJSON_IsObject(data)
        ? cJSON_GetObjectItemCaseSensitive(data, "encryptResult")
        : nullptr;
    if (!cJSON_IsString(encrypted) || encrypted->valuestring == nullptr) {
        cJSON_Delete(root);
        *error = "公交响应缺少加密数据";
        return false;
    }
    const std::string encoded = encrypted->valuestring;
    cJSON_Delete(root);

    size_t decoded_size = 0;
    const int size_result = mbedtls_base64_decode(
        nullptr, 0, &decoded_size,
        reinterpret_cast<const unsigned char*>(encoded.data()), encoded.size());
    if (size_result != MBEDTLS_ERR_BASE64_BUFFER_TOO_SMALL || decoded_size == 0) {
        *error = "公交数据 Base64 无效";
        return false;
    }
    std::vector<unsigned char> decoded(decoded_size);
    size_t actual_size = 0;
    if (mbedtls_base64_decode(
            decoded.data(), decoded.size(), &actual_size,
            reinterpret_cast<const unsigned char*>(encoded.data()), encoded.size()) != 0) {
        *error = "公交数据 Base64 解码失败";
        return false;
    }
    decoded.resize(actual_size);
    if (decoded.empty() || decoded.size() % 16 != 0) {
        *error = "公交密文长度无效";
        return false;
    }

    std::vector<unsigned char> decrypted(decoded.size());
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    if (mbedtls_aes_setkey_dec(
            &aes, reinterpret_cast<const unsigned char*>(kAesKey), 256) != 0) {
        mbedtls_aes_free(&aes);
        *error = "公交 AES 初始化失败";
        return false;
    }
    for (size_t offset = 0; offset < decoded.size(); offset += 16) {
        if (mbedtls_aes_crypt_ecb(
                &aes, MBEDTLS_AES_DECRYPT, decoded.data() + offset, decrypted.data() + offset) != 0) {
            mbedtls_aes_free(&aes);
            *error = "公交 AES 解密失败";
            return false;
        }
    }
    mbedtls_aes_free(&aes);

    const unsigned char padding = decrypted.back();
    if (padding == 0 || padding > 16 || padding > decrypted.size()) {
        *error = "公交数据填充无效";
        return false;
    }
    for (size_t index = decrypted.size() - padding; index < decrypted.size(); ++index) {
        if (decrypted[index] != padding) {
            *error = "公交数据填充损坏";
            return false;
        }
    }
    plaintext->assign(
        reinterpret_cast<const char*>(decrypted.data()), decrypted.size() - padding);
    return true;
}

bool ParseTransitPayload(
    const std::string& plaintext, const TransitConfig& config, DashboardData* data,
    std::string* error) {
    if (data == nullptr || error == nullptr) {
        return false;
    }
    cJSON* root = cJSON_Parse(plaintext.c_str());
    if (root == nullptr) {
        *error = "公交明文 JSON 无效";
        return false;
    }

    std::vector<TransitDirection> directions = BuildTransitDirections(config);

    cJSON* lines = cJSON_GetObjectItemCaseSensitive(root, "lines");
    if (!cJSON_IsArray(lines)) {
        cJSON_Delete(root);
        *error = "公交数据缺少线路";
        return false;
    }

    cJSON* line_item = nullptr;
    cJSON_ArrayForEach(line_item, lines) {
        if (!cJSON_IsObject(line_item)) {
            continue;
        }
        cJSON* line = cJSON_GetObjectItemCaseSensitive(line_item, "line");
        const std::string line_id = cJSON_IsObject(line) ? GetJsonString(line, "lineId", "") : "";
        const int target_order = GetJsonInt(line_item, "targetOrder", -1);

        int direction_index = -1;
        for (size_t index = 0; index < config.directions.size(); ++index) {
            if (config.directions[index].line_id == line_id &&
                config.directions[index].target_order == target_order) {
                direction_index = static_cast<int>(index);
                break;
            }
        }
        if (direction_index < 0) {
            continue;
        }

        std::vector<int> minutes;
        cJSON* buses = cJSON_GetObjectItemCaseSensitive(line_item, "buses");
        cJSON* bus = nullptr;
        cJSON_ArrayForEach(bus, buses) {
            const int travel_time = GetJsonInt(bus, "travelTime", -1);
            if (travel_time < 0) {
                continue;
            }
            minutes.push_back(travel_time <= 45 ? 0 : (travel_time + 59) / 60);
        }
        std::sort(minutes.begin(), minutes.end());
        directions[direction_index].arrivals.clear();
        const size_t arrival_count = std::min<size_t>(3, minutes.size());
        for (size_t index = 0; index < arrival_count; ++index) {
            directions[direction_index].arrivals.push_back({minutes[index]});
        }
    }

    cJSON_Delete(root);
    data->transit_directions = std::move(directions);
    return true;
}

bool ParseWeather(const std::string& body, TransitWeather* weather) {
    if (weather == nullptr) {
        return false;
    }
    cJSON* root = cJSON_Parse(body.c_str());
    if (root == nullptr) {
        return false;
    }
    cJSON* current = cJSON_GetObjectItemCaseSensitive(root, "current");
    cJSON* temperature = cJSON_IsObject(current)
        ? cJSON_GetObjectItemCaseSensitive(current, "temperature_2m")
        : nullptr;
    cJSON* weather_code = cJSON_IsObject(current)
        ? cJSON_GetObjectItemCaseSensitive(current, "weather_code")
        : nullptr;
    if (!cJSON_IsNumber(temperature) || !cJSON_IsNumber(weather_code)) {
        cJSON_Delete(root);
        return false;
    }
    weather->available = true;
    weather->temperature_c = static_cast<int>(std::lround(temperature->valuedouble));
    weather->weather_code = weather_code->valueint;
    cJSON_Delete(root);
    return true;
}

std::string SerializeCache(const DashboardData& data) {
    cJSON* root = cJSON_CreateObject();
    if (root == nullptr) {
        return {};
    }
    cJSON_AddStringToObject(root, "updated", data.updated_time.c_str());
    cJSON* weather = cJSON_AddObjectToObject(root, "weather");
    cJSON_AddBoolToObject(weather, "available", data.weather.available);
    cJSON_AddNumberToObject(weather, "temperature", data.weather.temperature_c);
    cJSON_AddNumberToObject(weather, "weather_code", data.weather.weather_code);
    cJSON* directions = cJSON_AddArrayToObject(root, "directions");
    for (const auto& direction : data.transit_directions) {
        cJSON* item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "route", direction.route.c_str());
        cJSON_AddStringToObject(item, "label", direction.direction_label.c_str());
        cJSON_AddStringToObject(item, "next", direction.next_stop.c_str());
        cJSON_AddStringToObject(item, "destination", direction.destination.c_str());
        cJSON* arrivals = cJSON_AddArrayToObject(item, "arrivals");
        for (const auto& arrival : direction.arrivals) {
            cJSON_AddItemToArray(arrivals, cJSON_CreateNumber(arrival.minutes));
        }
        cJSON_AddItemToArray(directions, item);
    }

    char* printed = cJSON_PrintUnformatted(root);
    std::string serialized = printed == nullptr ? "" : printed;
    if (printed != nullptr) {
        cJSON_free(printed);
    }
    cJSON_Delete(root);
    return serialized;
}

bool DeserializeCache(const std::string& payload, DashboardData* data) {
    if (data == nullptr || payload.empty()) {
        return false;
    }
    cJSON* root = cJSON_Parse(payload.c_str());
    if (root == nullptr) {
        return false;
    }
    data->updated_time = GetJsonString(root, "updated", "");
    cJSON* weather = cJSON_GetObjectItemCaseSensitive(root, "weather");
    if (cJSON_IsObject(weather)) {
        cJSON* available = cJSON_GetObjectItemCaseSensitive(weather, "available");
        data->weather.available = cJSON_IsTrue(available);
        data->weather.temperature_c = GetJsonInt(weather, "temperature", 0);
        data->weather.weather_code = GetJsonInt(weather, "weather_code", 0);
    }

    std::vector<TransitDirection> parsed_directions;
    cJSON* directions = cJSON_GetObjectItemCaseSensitive(root, "directions");
    cJSON* item = nullptr;
    cJSON_ArrayForEach(item, directions) {
        if (!cJSON_IsObject(item)) {
            continue;
        }
        TransitDirection direction;
        direction.route = GetJsonString(item, "route", "");
        direction.direction_label = GetJsonString(item, "label", "");
        direction.next_stop = GetJsonString(item, "next", "");
        direction.destination = GetJsonString(item, "destination", "");
        cJSON* arrivals = cJSON_GetObjectItemCaseSensitive(item, "arrivals");
        cJSON* arrival = nullptr;
        cJSON_ArrayForEach(arrival, arrivals) {
            if (cJSON_IsNumber(arrival)) {
                direction.arrivals.push_back({arrival->valueint});
            }
        }
        parsed_directions.push_back(std::move(direction));
    }
    cJSON_Delete(root);
    if (parsed_directions.empty()) {
        return false;
    }
    data->transit_directions = std::move(parsed_directions);
    return true;
}

void SaveCache(const DashboardData& data) {
    const std::string payload = SerializeCache(data);
    if (payload.empty()) {
        return;
    }
    Settings settings(kCacheNamespace, true);
    settings.SetString(kCachePayloadKey, payload);
    settings.SetInt(kWeatherAtKey, IsClockValid() ? static_cast<int32_t>(time(nullptr)) : 0);
}

bool LoadCache(DashboardData* data, int64_t* weather_at) {
    if (data == nullptr || weather_at == nullptr) {
        return false;
    }
    Settings settings(kCacheNamespace);
    const std::string payload = settings.GetString(kCachePayloadKey, "");
    *weather_at = settings.GetInt(kWeatherAtKey, 0);
    return DeserializeCache(payload, data);
}

}  // namespace

std::vector<TransitDirection> BuildTransitDirections(const TransitConfig& config) {
    std::vector<TransitDirection> directions;
    directions.reserve(config.directions.size());
    for (const auto& spec : config.directions) {
        TransitDirection direction;
        direction.route = spec.route;
        direction.direction_label = spec.direction_label;
        direction.next_stop = spec.next_stop;
        direction.destination = spec.destination;
        directions.push_back(std::move(direction));
    }
    return directions;
}

DashboardLoadResult LoadDashboardData(DashboardPeriod period) {
    DashboardLoadResult result;
    result.data.period = period;

    const TransitConfig config = LoadTransitConfig();
    g_tz_posix = config.tz_posix.empty() ? "CST-8" : config.tz_posix;

    EnsureClock();
    LocalClockText clock = FormatLocalClock();
    result.data.current_time = clock.time;
    result.data.current_date = clock.date;
    result.data.current_weekday = clock.weekday;

    DashboardData cached;
    int64_t weather_at = 0;
    const bool has_cache = LoadCache(&cached, &weather_at);
    if (has_cache) {
        result.data.weather = cached.weather;
        result.data.updated_time = cached.updated_time;
    }

    const HttpResponse bus_response = HttpGet(BuildChelaileUrl(config), true, kBusTimeoutMs);
    std::string transit_plaintext;
    std::string transit_error;
    bool transit_ok = bus_response.ok &&
        DecryptChelaileEnvelope(bus_response.body, &transit_plaintext, &transit_error) &&
        ParseTransitPayload(transit_plaintext, config, &result.data, &transit_error);
    if (!transit_ok) {
        if (transit_error.empty()) {
            transit_error = bus_response.error.empty() ? "公交查询失败" : bus_response.error;
        }
        if (has_cache) {
            result.data = std::move(cached);
            clock = FormatLocalClock();
            result.data.current_time = clock.time;
            result.data.current_date = clock.date;
            result.data.current_weekday = clock.weekday;
            result.data.stale = true;
            result.data.sync_status = "公交暂不可用，显示上次数据";
            result.success = true;
            result.status_message = result.data.sync_status;
            ESP_LOGW(kTag, "bus refresh failed, using cache: %s", transit_error.c_str());
            return result;
        }
        result.data.transit_directions = BuildTransitDirections(config);
        result.data.sync_status = transit_error;
        result.status_message = transit_error;
        result.success = false;
        return result;
    }

    const time_t now = time(nullptr);
    const bool weather_expired = !result.data.weather.available || !IsClockValid() || weather_at <= 0 ||
        now < weather_at || now - weather_at >= kWeatherRefreshSeconds;
    if (weather_expired) {
        const HttpResponse weather_response = HttpGet(BuildWeatherUrl(config), false, kWeatherTimeoutMs);
        TransitWeather refreshed_weather;
        if (weather_response.ok && ParseWeather(weather_response.body, &refreshed_weather)) {
            result.data.weather = refreshed_weather;
        } else {
            ESP_LOGW(
                kTag, "weather refresh failed: %s",
                weather_response.error.empty() ? "invalid weather payload" : weather_response.error.c_str());
        }
    }

    clock = FormatLocalClock();
    result.data.current_time = clock.time;
    result.data.current_date = clock.date;
    result.data.current_weekday = clock.weekday;
    result.data.updated_time = clock.time;
    result.data.stale = false;
    result.data.sync_status = "已更新";
    SaveCache(result.data);
    result.success = true;
    result.status_message = result.data.sync_status;
    return result;
}
