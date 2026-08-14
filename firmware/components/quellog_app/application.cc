#include "application.h"

#include <esp_log.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace {

constexpr char kTag[] = "Application";
constexpr int kStatsPageIndex = 0;
constexpr unsigned long kRefreshWatchdogTimeoutMs = 75000;
constexpr int kRefreshSupervisorPollMs = 250;

}  // namespace

Application::Application()
    : board_(Board::GetInstance()) {
}

void Application::RefreshSupervisorTaskEntry(void* argument) {
    auto* application = static_cast<Application*>(argument);
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        while (application->refresh_watchdog_started_ms_.load(std::memory_order_acquire) != 0) {
            vTaskDelay(pdMS_TO_TICKS(kRefreshSupervisorPollMs));
            const unsigned long started_ms =
                application->refresh_watchdog_started_ms_.load(std::memory_order_acquire);
            if (started_ms == 0) {
                break;
            }
            const unsigned long now_ms = static_cast<unsigned long>(esp_timer_get_time() / 1000);
            if (now_ms - started_ms > kRefreshWatchdogTimeoutMs) {
                ESP_LOGE(
                    kTag, "refresh exceeded %u ms; restarting for recovery",
                    static_cast<unsigned>(kRefreshWatchdogTimeoutMs));
                esp_restart();
            }
        }
    }
}

void Application::StartRefreshSupervisor() {
    if (refresh_supervisor_task_ != nullptr) {
        return;
    }
    const BaseType_t created = xTaskCreatePinnedToCore(
        RefreshSupervisorTaskEntry,
        "refresh_guard",
        3072,
        this,
        5,
        &refresh_supervisor_task_,
        1);
    if (created != pdPASS) {
        refresh_supervisor_task_ = nullptr;
        ESP_LOGE(kTag, "failed to create refresh supervisor");
    }
}

void Application::ArmRefreshSupervisor() {
    unsigned long now_ms = static_cast<unsigned long>(esp_timer_get_time() / 1000);
    if (now_ms == 0) {
        now_ms = 1;
    }
    refresh_watchdog_started_ms_.store(now_ms, std::memory_order_release);
    if (refresh_supervisor_task_ != nullptr) {
        xTaskNotifyGive(refresh_supervisor_task_);
    }
}

void Application::DisarmRefreshSupervisor() {
    refresh_watchdog_started_ms_.store(0, std::memory_order_release);
}

void Application::HandlePowerOffRequest() {
    DisarmRefreshSupervisor();
    if (display_ != nullptr) {
        display_->RequestFullRefresh();
        display_->BeginPage();
        display_->Clear(true);
        display_->EndPage();
    }
    board_.NotifyPowerOffScreenCleared();
    vTaskSuspend(nullptr);
    while (true) {
        vTaskDelay(portMAX_DELAY);
    }
}

void Application::Initialize() {
    ESP_LOGI(kTag, "initialize start");
    display_ = board_.GetDisplay();
    ESP_LOGI(kTag, "display acquired");
    pages_ = UiPageRegistry::CreateDefault();
    board_.SetNetworkEventCallback([this](NetworkEvent event, const std::string& data) {
        HandleNetworkEvent(event, data);
    });
    LoadSettings();
    // 首屏即显示配置的线路标签，避免无数据时空白
    dashboard_.transit_directions = BuildTransitDirections(LoadTransitConfig());
    dashboard_.period = stats_period_;
    dashboard_.sync_status = "等待公交数据";
    dashboard_data_state_ = DashboardDataState::Loading;
    state_.store(kDeviceStateStarting, std::memory_order_release);
    UpdateDeviceState();
    last_refresh_us_ = esp_timer_get_time();
    MarkCurrentAutoRefreshSlotHandled();
    ESP_LOGI(kTag, "first render begin");
    RenderCurrentPage(true);
    ESP_LOGI(kTag, "first render end");
    if (current_page_index_ == kStatsPageIndex || IsRecentRecordsPage()) {
        refresh_requested_.store(true, std::memory_order_release);
    }
}

void Application::Run() {
    app_task_ = xTaskGetCurrentTaskHandle();
    board_.SetInputWakeTask(app_task_);
    StartRefreshSupervisor();

    while (true) {
        if (board_.IsPowerOffRequested()) {
            HandlePowerOffRequest();
        }

        InputEvent event;
        if (board_.PollInput(event)) {
            HandleInput(event);
        }

        if (board_.IsPowerOffRequested()) {
            HandlePowerOffRequest();
        }

        const int64_t now_us = esp_timer_get_time();
        if (ShouldAutoRefresh(now_us)) {
            TriggerRefresh();
        }

        CheckRefreshNetworkTimeout(now_us);

        if (HasBatteryChargingStateChanged(now_us)) {
            if (IsSettingsPage() || board_.IsWifiConfigMode()) {
                RenderCurrentPage(false);
            }
        }

        if (network_state_dirty_.exchange(false, std::memory_order_acq_rel)) {
            UpdateDeviceState();
            UpdateSettingsWebServer();
            if (IsSettingsPage() || board_.IsWifiConfigMode()) {
                RenderCurrentPage(true);
            }
        }

        if (refresh_requested_.exchange(false, std::memory_order_acq_rel)) {
            TriggerRefresh();
        }

        const int wait_ms = CalculateIdleWaitMs(esp_timer_get_time());
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_ms));
    }
}
