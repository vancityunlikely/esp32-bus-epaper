#include "settings_web_server.h"

#include <esp_err.h>
#include <esp_log.h>

#include <string>

#include "transit_config.h"

namespace {

constexpr char kTag[] = "SettingsWeb";
constexpr size_t kMaxBodyLength = 8192;

extern const char settings_html_start[] asm("_binary_settings_html_start");

void SendJson(httpd_req_t* req, const std::string& body) {
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Connection", "close");
    httpd_resp_send(req, body.c_str(), HTTPD_RESP_USE_STRLEN);
}

bool ReadRequestBody(httpd_req_t* req, std::string* body) {
    if (body == nullptr || req->content_len <= 0 || req->content_len > kMaxBodyLength) {
        return false;
    }

    body->resize(static_cast<size_t>(req->content_len));
    int total_received = 0;
    while (total_received < req->content_len) {
        const int received = httpd_req_recv(req, body->data() + total_received, req->content_len - total_received);
        if (received <= 0) {
            return false;
        }
        total_received += received;
    }
    return true;
}

}  // namespace

SettingsWebServer::~SettingsWebServer() {
    Stop();
}

bool SettingsWebServer::Start() {
    if (server_ != nullptr) {
        return true;
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_uri_handlers = 4;
    config.recv_wait_timeout = 10;
    config.send_wait_timeout = 10;
    esp_err_t err = httpd_start(&server_, &config);
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "failed to start settings web server: %s", esp_err_to_name(err));
        server_ = nullptr;
        return false;
    }

    httpd_uri_t index_handler = {};
    index_handler.uri = "/";
    index_handler.method = HTTP_GET;
    index_handler.handler = [](httpd_req_t* req) -> esp_err_t {
        httpd_resp_set_type(req, "text/html; charset=utf-8");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        httpd_resp_set_hdr(req, "Connection", "close");
        httpd_resp_send(req, settings_html_start, HTTPD_RESP_USE_STRLEN);
        return ESP_OK;
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server_, &index_handler));

    httpd_uri_t get_transit_handler = {};
    get_transit_handler.uri = "/api/transit";
    get_transit_handler.method = HTTP_GET;
    get_transit_handler.handler = [](httpd_req_t* req) -> esp_err_t {
        SendJson(req, SerializeTransitConfig(LoadTransitConfig()));
        return ESP_OK;
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server_, &get_transit_handler));

    httpd_uri_t post_transit_handler = {};
    post_transit_handler.uri = "/api/transit";
    post_transit_handler.method = HTTP_POST;
    post_transit_handler.handler = [](httpd_req_t* req) -> esp_err_t {
        std::string payload;
        if (!ReadRequestBody(req, &payload)) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid payload");
            return ESP_FAIL;
        }

        TransitConfig config = LoadTransitConfig();
        if (!ParseTransitConfig(payload, &config)) {
            SendJson(req, "{\"success\":false,\"error\":\"JSON 无效\"}");
            return ESP_OK;
        }
        if (config.city_id.empty()) {
            SendJson(req, "{\"success\":false,\"error\":\"请填写城市码\"}");
            return ESP_OK;
        }
        if (config.directions.empty()) {
            SendJson(req, "{\"success\":false,\"error\":\"请至少配置一条线路\"}");
            return ESP_OK;
        }

        SaveTransitConfig(config);
        SendJson(req, "{\"success\":true}");
        return ESP_OK;
    };
    ESP_ERROR_CHECK(httpd_register_uri_handler(server_, &post_transit_handler));

    ESP_LOGI(kTag, "settings web server started");
    return true;
}

void SettingsWebServer::Stop() {
    if (server_ == nullptr) {
        return;
    }
    httpd_stop(server_);
    server_ = nullptr;
    ESP_LOGI(kTag, "settings web server stopped");
}
