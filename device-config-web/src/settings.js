import "./styles.css";
import { loadTransitConfig, saveTransitConfig } from "./api.js";

const cityIdInput = document.querySelector("#city-id");
const latitudeInput = document.querySelector("#latitude");
const longitudeInput = document.querySelector("#longitude");
const timezoneInput = document.querySelector("#timezone");
const tzPosixInput = document.querySelector("#tz-posix");
const directionsInput = document.querySelector("#directions");
const hintEl = document.querySelector("#hint");
const saveButton = document.querySelector("#save");
const statusEl = document.querySelector("#status");

function setStatus(text, tone = "neutral") {
  statusEl.textContent = text;
  statusEl.dataset.tone = tone;
}

function setBusy(isBusy) {
  saveButton.disabled = isBusy;
  [
    cityIdInput,
    latitudeInput,
    longitudeInput,
    timezoneInput,
    tzPosixInput,
    directionsInput
  ].forEach((element) => {
    element.disabled = isBusy;
  });
}

function serializeDirections(directions) {
  if (!Array.isArray(directions)) {
    return "";
  }
  return directions
    .map((direction) =>
      [
        direction.route,
        direction.direction_label,
        direction.next_stop,
        direction.destination,
        direction.line_id,
        direction.station_id,
        direction.target_order
      ]
        .map((value) => (value == null ? "" : String(value)))
        .join("|")
    )
    .join("\n");
}

function parseDirections(text) {
  return text
    .split("\n")
    .map((line) => line.trim())
    .filter((line) => line.length > 0)
    .map((line) => {
      const parts = line.split("|").map((part) => part.trim());
      return {
        route: parts[0] || "",
        direction_label: parts[1] || "",
        next_stop: parts[2] || "",
        destination: parts[3] || "",
        line_id: parts[4] || "",
        station_id: parts[5] || "",
        target_order: Number.parseInt(parts[6] || "0", 10) || 0
      };
    });
}

async function loadSettings() {
  try {
    const config = await loadTransitConfig();
    cityIdInput.value = typeof config.city_id === "string" ? config.city_id : "";
    latitudeInput.value = config.latitude ?? "";
    longitudeInput.value = config.longitude ?? "";
    timezoneInput.value = typeof config.timezone === "string" ? config.timezone : "";
    tzPosixInput.value = typeof config.tz_posix === "string" ? config.tz_posix : "";
    directionsInput.value = serializeDirections(config.directions);
    setStatus("");
  } catch (error) {
    hintEl.textContent = "配置读取失败。";
    setStatus(error instanceof Error ? error.message : "配置读取失败。", "error");
  }
}

async function handleSave() {
  const cityId = cityIdInput.value.trim();
  const directions = parseDirections(directionsInput.value);

  if (!cityId) {
    setStatus("请填写城市码。", "error");
    cityIdInput.focus();
    return;
  }
  if (directions.length === 0) {
    setStatus("请至少配置一条线路。", "error");
    directionsInput.focus();
    return;
  }

  setBusy(true);
  setStatus("正在保存...");

  try {
    const result = await saveTransitConfig({
      city_id: cityId,
      latitude: Number.parseFloat(latitudeInput.value) || 0,
      longitude: Number.parseFloat(longitudeInput.value) || 0,
      timezone: timezoneInput.value.trim(),
      tz_posix: tzPosixInput.value.trim(),
      directions
    });
    if (!result.success) {
      throw new Error(result.error || "保存失败");
    }
    setStatus("已保存，按设备确认键或下次自动刷新生效。", "success");
  } catch (error) {
    setStatus(error instanceof Error ? error.message : "保存失败", "error");
  } finally {
    setBusy(false);
  }
}

saveButton.addEventListener("click", () => {
  void handleSave();
});

void loadSettings();
