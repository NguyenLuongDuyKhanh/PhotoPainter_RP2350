/*
 * configuration.json — single SD-card configuration file.
 *
 * Schema:
 *   {
 *     "saved_wifi": [
 *       { "ssid": "...", "password": "..." },
 *       ...
 *     ],
 *     "ntp_epoch": 0,
 *     "sleep_interval_s": 60,
 *     "dashboard_enabled": true,
 *     "dashboard_images_per_display": 2,
 *     "dashboard_images_since_display": 0,
 *     "image_rotation_degrees": 0,
 *     "pic_index": 1
 *   }
 *
 * The file is created with defaults if it does not exist.
 * saved_wifi entries with an empty password are silently skipped when loaded.
 */

#include "configuration_manager.h"

#include "ff.h"
#include "f_util.h"
#include "hw_config.h"
#include "log.h"
#include "nlohmann/json.hpp"
#include "sd_card.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#ifndef GALLERY_DEFAULT_SLEEP_INTERVAL_S
#error GALLERY_DEFAULT_SLEEP_INTERVAL_S must be provided by CMake
#endif
#ifndef GALLERY_DEFAULT_DASHBOARD_IMAGES_PER_DISPLAY
#error GALLERY_DEFAULT_DASHBOARD_IMAGES_PER_DISPLAY must be provided by CMake
#endif
#ifndef GALLERY_DEFAULT_IMAGE_ROTATION_DEGREES
#error GALLERY_DEFAULT_IMAGE_ROTATION_DEGREES must be provided by CMake
#endif

#define CONFIG_PATH          "0:/configuration.json"
#define CONFIG_MAX_SIZE      (64u * 1024u)

struct saved_wifi_credential_t {
    std::string ssid;
    std::string password;
};

static std::vector<saved_wifi_credential_t> saved_wifi_credentials;
static time_t cached_ntp_epoch;
static uint32_t cached_sleep_interval_s = GALLERY_DEFAULT_SLEEP_INTERVAL_S;
static bool cached_dashboard_enabled = true;
static uint32_t cached_dashboard_images_per_display =
    GALLERY_DEFAULT_DASHBOARD_IMAGES_PER_DISPLAY;
static uint32_t cached_dashboard_images_since_display;
static uint16_t cached_image_rotation_degrees =
    GALLERY_DEFAULT_IMAGE_ROTATION_DEGREES;
static int cached_pic_index = 1;
static bool config_loaded;

/* ------------------------------------------------------------------ */
/* Internal helpers                                                     */
/* ------------------------------------------------------------------ */

static FRESULT mount_card(sd_card_t *card)
{
    if (log_is_active()) {
        return FR_OK;
    }
    return f_mount(&card->fatfs, card->pcName, 1);
}

static int unmount_card(sd_card_t *card, int status)
{
    if (log_is_active()) {
        return status;
    }
    FRESULT result = f_unmount(card->pcName);
    if (result != FR_OK) {
        LOG_ERROR("f_unmount error: %s (%d)", FRESULT_str(result), result);
        return -1;
    }
    return status;
}

/** Write a JSON object to CONFIG_PATH, overwriting any previous content. */
static int write_config(sd_card_t *card, const nlohmann::json &doc)
{
    const std::string contents = doc.dump(4) + "\n";

    FIL file;
    FRESULT result = f_open(&file, CONFIG_PATH,
                            FA_CREATE_ALWAYS | FA_WRITE);
    if (result != FR_OK) {
        LOG_ERROR("f_open(%s) error: %s (%d)",
                  CONFIG_PATH, FRESULT_str(result), result);
        return unmount_card(card, -1);
    }

    UINT bytes_written = 0;
    result = f_write(&file, contents.data(),
                     static_cast<UINT>(contents.size()), &bytes_written);
    bool success = result == FR_OK &&
                   bytes_written == static_cast<UINT>(contents.size());
    if (!success) {
        LOG_ERROR("f_write(%s) failed: %s (%d), wrote %u of %u bytes",
                  CONFIG_PATH, FRESULT_str(result), result,
                  static_cast<unsigned int>(bytes_written),
                  static_cast<unsigned int>(contents.size()));
    }

    if (result == FR_OK) {
        result = f_sync(&file);
        if (result != FR_OK) {
            LOG_ERROR("f_sync(%s) error: %s (%d)",
                      CONFIG_PATH, FRESULT_str(result), result);
            success = false;
        }
    }

    result = f_close(&file);
    if (result != FR_OK) {
        LOG_ERROR("f_close(%s) error: %s (%d)",
                  CONFIG_PATH, FRESULT_str(result), result);
        success = false;
    }

    return success ? 0 : -1;
}

/** Build a JSON document from the current in-memory state. */
static nlohmann::json build_config_doc(void)
{
    nlohmann::json wifi_array = nlohmann::json::array();
    for (const auto &cred : saved_wifi_credentials) {
        wifi_array.push_back({{"ssid", cred.ssid}, {"password", cred.password}});
    }
    return nlohmann::json{
        {"saved_wifi",       wifi_array},
        {"ntp_epoch",        static_cast<long long>(cached_ntp_epoch)},
        {"sleep_interval_s", static_cast<unsigned int>(cached_sleep_interval_s)},
        {"dashboard_enabled", cached_dashboard_enabled},
        {"dashboard_images_per_display",
         static_cast<unsigned int>(cached_dashboard_images_per_display)},
        {"dashboard_images_since_display",
         static_cast<unsigned int>(cached_dashboard_images_since_display)},
        {"image_rotation_degrees",
         static_cast<unsigned int>(cached_image_rotation_degrees)},
        {"pic_index",        cached_pic_index}
    };
}

static int persist_current_config(void)
{
    if (!config_loaded) {
        LOG_ERROR("Cannot persist configuration before it is loaded");
        return -1;
    }

    sd_card_t *card = sd_get_by_num(0);
    if (card == nullptr) {
        LOG_ERROR("No SD card is configured");
        return -1;
    }

    FRESULT result = mount_card(card);
    if (result != FR_OK) {
        LOG_ERROR("f_mount error: %s (%d)", FRESULT_str(result), result);
        return -1;
    }

    const nlohmann::json doc = build_config_doc();
    return unmount_card(card, write_config(card, doc));
}

/* ------------------------------------------------------------------ */
/* Public API                                                           */
/* ------------------------------------------------------------------ */

int config_init(void)
{
    saved_wifi_credentials.clear();
    cached_ntp_epoch = 0;
    cached_sleep_interval_s = GALLERY_DEFAULT_SLEEP_INTERVAL_S;
    cached_dashboard_enabled = true;
    cached_dashboard_images_per_display =
        GALLERY_DEFAULT_DASHBOARD_IMAGES_PER_DISPLAY;
    cached_dashboard_images_since_display = 0;
    cached_image_rotation_degrees = GALLERY_DEFAULT_IMAGE_ROTATION_DEGREES;
    cached_pic_index = 1;
    config_loaded = false;

    sd_card_t *card = sd_get_by_num(0);
    if (card == nullptr) {
        LOG_ERROR("No SD card is configured");
        return -1;
    }

    FRESULT result = mount_card(card);
    if (result != FR_OK) {
        LOG_ERROR("f_mount error: %s (%d)", FRESULT_str(result), result);
        return -1;
    }

    /* ---- Try to open existing file ---- */
    FIL file;
    result = f_open(&file, CONFIG_PATH, FA_READ);

    if (result == FR_NO_FILE) {
        /* File does not exist — create it with defaults. */
        LOG_INFO("%s not found; creating with defaults", CONFIG_PATH);
        const nlohmann::json defaults = build_config_doc();
        int create_result = write_config(card, defaults);
        if (create_result == 0) {
            LOG_INFO("Created %s with defaults", CONFIG_PATH);
            config_loaded = true;
        }
        return unmount_card(card, create_result);
    }

    if (result != FR_OK) {
        LOG_ERROR("f_open(%s) error: %s (%d)",
                  CONFIG_PATH, FRESULT_str(result), result);
        return unmount_card(card, -1);
    }

    /* ---- Read existing file ---- */
    FSIZE_t file_size = f_size(&file);
    if (file_size > CONFIG_MAX_SIZE) {
        LOG_ERROR("%s exceeds the %u-byte limit", CONFIG_PATH,
                  static_cast<unsigned int>(CONFIG_MAX_SIZE));
        f_close(&file);
        return unmount_card(card, -1);
    }

    std::string contents(static_cast<size_t>(file_size), '\0');
    bool success = true;
    if (file_size > 0) {
        UINT bytes_read = 0;
        result = f_read(&file, &contents[0],
                        static_cast<UINT>(file_size), &bytes_read);
        if (result != FR_OK || bytes_read != file_size) {
            LOG_ERROR("f_read(%s) failed: %s (%d), read %u of %u bytes",
                      CONFIG_PATH, FRESULT_str(result), result,
                      static_cast<unsigned int>(bytes_read),
                      static_cast<unsigned int>(file_size));
            success = false;
        }
    }

    result = f_close(&file);
    if (result != FR_OK) {
        LOG_ERROR("f_close(%s) error: %s (%d)",
                  CONFIG_PATH, FRESULT_str(result), result);
        success = false;
    }

    if (unmount_card(card, success ? 0 : -1) != 0) {
        return -1;
    }

    /* ---- Parse JSON ---- */
    const nlohmann::json doc =
        nlohmann::json::parse(contents, nullptr, false);
    if (doc.is_discarded()) {
        LOG_ERROR("%s contains invalid JSON", CONFIG_PATH);
        return -1;
    }
    if (!doc.is_object()) {
        LOG_ERROR("%s must be a JSON object", CONFIG_PATH);
        return -1;
    }

    /* ---- Load saved_wifi ---- */
    if (doc.contains("saved_wifi") && doc["saved_wifi"].is_array()) {
        const auto &wifi_array = doc["saved_wifi"];
        std::vector<saved_wifi_credential_t> loaded;
        for (size_t i = 0; i < wifi_array.size(); ++i) {
            const auto &entry = wifi_array[i];
            if (!entry.is_object() ||
                !entry.contains("ssid") || !entry["ssid"].is_string() ||
                !entry.contains("password") || !entry["password"].is_string()) {
                LOG_ERROR("%s entry %u must have string ssid and password",
                          CONFIG_PATH, static_cast<unsigned int>(i));
                return -1;
            }
            const auto &pw = entry["password"].get_ref<const std::string &>();
            if (!pw.empty()) {
                loaded.push_back({
                    entry["ssid"].get_ref<const std::string &>(),
                    pw
                });
            }
        }
        saved_wifi_credentials.swap(loaded);
        LOG_INFO("Loaded %u saved Wi-Fi network(s) from %s",
                 static_cast<unsigned int>(saved_wifi_credentials.size()),
                 CONFIG_PATH);
    } else {
        LOG_INFO("No saved_wifi array in %s; starting with empty list",
                 CONFIG_PATH);
    }

    /* ---- Load ntp_epoch ---- */
    if (doc.contains("ntp_epoch") && doc["ntp_epoch"].is_number_integer()) {
        long long epoch_ll = doc["ntp_epoch"].get<long long>();
        if (epoch_ll > 0) {
            cached_ntp_epoch = static_cast<time_t>(epoch_ll);
            LOG_INFO("Loaded cached NTP epoch %lld from %s",
                     epoch_ll, CONFIG_PATH);
        }
    }

    /* ---- Load sleep_interval_s ---- */
    if (doc.contains("sleep_interval_s") &&
        doc["sleep_interval_s"].is_number_unsigned()) {
        uint32_t s = doc["sleep_interval_s"].get<uint32_t>();
        if (s >= 1u && s <= 86400u) {
            cached_sleep_interval_s = s;
            LOG_INFO("Loaded gallery sleep interval %u s from %s",
                     (unsigned int)s, CONFIG_PATH);
        }
    }

    /* ---- Load Dashboard settings ---- */
    if (doc.contains("dashboard_enabled") &&
        doc["dashboard_enabled"].is_boolean()) {
        cached_dashboard_enabled = doc["dashboard_enabled"].get<bool>();
    }
    if (doc.contains("dashboard_images_per_display") &&
        doc["dashboard_images_per_display"].is_number_unsigned()) {
        uint64_t images_per_display =
            doc["dashboard_images_per_display"].get<uint64_t>();
        if (images_per_display > 0 && images_per_display <= UINT32_MAX) {
            cached_dashboard_images_per_display =
                static_cast<uint32_t>(images_per_display);
        }
    }
    if (doc.contains("dashboard_images_since_display") &&
        doc["dashboard_images_since_display"].is_number_unsigned()) {
        uint64_t images_since_display =
            doc["dashboard_images_since_display"].get<uint64_t>();
        if (images_since_display <= UINT32_MAX) {
            cached_dashboard_images_since_display =
                static_cast<uint32_t>(images_since_display);
        }
    }

    /* ---- Load image rotation ---- */
    if (doc.contains("image_rotation_degrees")) {
        const auto &degrees_value = doc["image_rotation_degrees"];
        if (degrees_value.is_number_unsigned()) {
            uint64_t degrees = degrees_value.get<uint64_t>();
            if (degrees == 0 || degrees == 180) {
                cached_image_rotation_degrees =
                    static_cast<uint16_t>(degrees);
            } else {
                LOG_ERROR("Invalid image_rotation_degrees in %s; using default",
                          CONFIG_PATH);
            }
        } else {
            LOG_ERROR("Invalid image_rotation_degrees in %s; using default",
                      CONFIG_PATH);
        }
    }

    /* ---- Load pic_index ---- */
    if (doc.contains("pic_index") && doc["pic_index"].is_number_integer()) {
        int idx = doc["pic_index"].get<int>();
        if (idx >= 1) {
            cached_pic_index = idx;
            LOG_INFO("Loaded pic index %d from %s", idx, CONFIG_PATH);
        }
    }

    config_loaded = true;
    return 0;
}

time_t config_get_ntp_epoch(void)
{
    return cached_ntp_epoch;
}

int config_save_ntp_epoch(time_t epoch)
{
    if (epoch <= 0) {
        LOG_ERROR("Refusing to save invalid NTP epoch");
        return -1;
    }

    cached_ntp_epoch = epoch;

    if (!config_loaded) {
        /* Nothing loaded yet — just update the in-memory value; the next
           config_init() will persist it once the SD card is available. */
        return 0;
    }

    sd_card_t *card = sd_get_by_num(0);
    if (card == nullptr) {
        LOG_ERROR("No SD card is configured");
        return -1;
    }

    FRESULT result = mount_card(card);
    if (result != FR_OK) {
        LOG_ERROR("f_mount error: %s (%d)", FRESULT_str(result), result);
        return -1;
    }

    const nlohmann::json doc = build_config_doc();
    int write_result = write_config(card, doc);
    if (write_result == 0) {
        LOG_INFO("Saved NTP epoch %lld to %s",
                 static_cast<long long>(epoch), CONFIG_PATH);
    }
    return unmount_card(card, write_result);
}

int saved_wifi_find_by_ssid(const uint8_t *ssid, size_t ssid_length,
                            size_t *credential_index)
{
    if (!config_loaded || credential_index == nullptr ||
        (ssid == nullptr && ssid_length > 0)) {
        return -1;
    }

    for (size_t i = 0; i < saved_wifi_credentials.size(); ++i) {
        const auto &cred = saved_wifi_credentials[i];
        if (cred.ssid.size() == ssid_length &&
            (ssid_length == 0 ||
             std::memcmp(cred.ssid.data(), ssid, ssid_length) == 0)) {
            *credential_index = i;
            return 1;
        }
    }
    return 0;
}

int saved_wifi_get_credentials(size_t credential_index, char *ssid,
                               size_t ssid_capacity, char *password,
                               size_t password_capacity)
{
    if (!config_loaded || ssid == nullptr || password == nullptr ||
        credential_index >= saved_wifi_credentials.size()) {
        return -1;
    }

    const auto &cred = saved_wifi_credentials[credential_index];
    if (cred.ssid.size() >= ssid_capacity ||
        cred.password.size() >= password_capacity) {
        return -1;
    }

    std::memcpy(ssid, cred.ssid.data(), cred.ssid.size());
    ssid[cred.ssid.size()] = '\0';
    std::memcpy(password, cred.password.data(), cred.password.size());
    password[cred.password.size()] = '\0';
    return 0;
}

int config_save_wifi(const char *ssid, const char *password)
{
    if (ssid == nullptr || password == nullptr ||
        ssid[0] == '\0' || password[0] == '\0') {
        LOG_ERROR("config_save_wifi: invalid ssid or password");
        return -1;
    }

    std::string new_ssid(ssid);
    std::string new_password(password);

    /* Replace existing entry or append. */
    bool replaced = false;
    for (auto &cred : saved_wifi_credentials) {
        if (cred.ssid == new_ssid) {
            cred.password = new_password;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        saved_wifi_credentials.push_back({new_ssid, new_password});
    }

    sd_card_t *card = sd_get_by_num(0);
    if (card == nullptr) {
        LOG_ERROR("No SD card is configured");
        return -1;
    }

    FRESULT result = mount_card(card);
    if (result != FR_OK) {
        LOG_ERROR("f_mount error: %s (%d)", FRESULT_str(result), result);
        return -1;
    }

    const nlohmann::json doc = build_config_doc();
    int write_result = write_config(card, doc);
    if (write_result == 0) {
        LOG_INFO("Saved Wi-Fi credential for SSID: %s", ssid);
    }
    return unmount_card(card, write_result);
}

int config_forget_wifi(const char *ssid)
{
    if (ssid == nullptr || ssid[0] == '\0') {
        return -1;
    }

    std::string target(ssid);
    size_t before = saved_wifi_credentials.size();
    saved_wifi_credentials.erase(
        std::remove_if(saved_wifi_credentials.begin(),
                       saved_wifi_credentials.end(),
                       [&target](const saved_wifi_credential_t &c) {
                           return c.ssid == target;
                       }),
        saved_wifi_credentials.end());

    if (saved_wifi_credentials.size() == before) {
        return 1; /* not found */
    }

    sd_card_t *card = sd_get_by_num(0);
    if (card == nullptr) {
        LOG_ERROR("No SD card is configured");
        return -1;
    }

    FRESULT result = mount_card(card);
    if (result != FR_OK) {
        LOG_ERROR("f_mount error: %s (%d)", FRESULT_str(result), result);
        return -1;
    }

    const nlohmann::json doc = build_config_doc();
    int write_result = write_config(card, doc);
    if (write_result == 0) {
        LOG_INFO("Removed saved Wi-Fi credential for SSID: %s", ssid);
    }
    return unmount_card(card, write_result);
}

uint32_t config_get_sleep_interval_s(void)
{
    return cached_sleep_interval_s;
}

int config_save_sleep_interval_s(uint32_t seconds)
{
    if (seconds < 1u) {
        seconds = 1u;
    } else if (seconds > 86400u) {
        seconds = 86400u;
    }

    cached_sleep_interval_s = seconds;

    if (!config_loaded) {
        return 0;
    }

    sd_card_t *card = sd_get_by_num(0);
    if (card == nullptr) {
        LOG_ERROR("No SD card is configured");
        return -1;
    }

    FRESULT result = mount_card(card);
    if (result != FR_OK) {
        LOG_ERROR("f_mount error: %s (%d)", FRESULT_str(result), result);
        return -1;
    }

    const nlohmann::json doc = build_config_doc();
    int write_result = write_config(card, doc);
    if (write_result == 0) {
        LOG_INFO("Saved gallery sleep interval %u s to %s",
                 (unsigned int)seconds, CONFIG_PATH);
    }
    return unmount_card(card, write_result);
}

int config_get_dashboard_enabled(void)
{
    return cached_dashboard_enabled ? 1 : 0;
}

uint32_t config_get_dashboard_images_per_display(void)
{
    return cached_dashboard_images_per_display;
}

uint32_t config_get_dashboard_images_since_display(void)
{
    return cached_dashboard_images_since_display;
}

uint16_t config_get_image_rotation_degrees(void)
{
    return cached_image_rotation_degrees;
}

int config_save_gallery_settings(uint32_t sleep_interval_s,
                                 int dashboard_enabled,
                                 uint32_t images_per_display)
{
    if (sleep_interval_s < 1u || sleep_interval_s > 86400u ||
        (dashboard_enabled != 0 && dashboard_enabled != 1) ||
        images_per_display == 0) {
        LOG_ERROR("Refusing invalid Gallery or Dashboard settings");
        return -1;
    }
    if (!config_loaded) {
        LOG_ERROR("Cannot save Gallery settings before configuration is loaded");
        return -1;
    }

    bool dashboard_settings_changed =
        cached_dashboard_enabled != (dashboard_enabled != 0) ||
        cached_dashboard_images_per_display != images_per_display;
    cached_sleep_interval_s = sleep_interval_s;
    cached_dashboard_enabled = dashboard_enabled != 0;
    cached_dashboard_images_per_display = images_per_display;
    if (dashboard_settings_changed) {
        cached_dashboard_images_since_display = 0;
    }

    int result = persist_current_config();
    if (result == 0) {
        LOG_INFO("Saved gallery and Dashboard settings");
    }
    return result;
}

int config_save_image_rotation_degrees(uint32_t degrees)
{
    if (degrees != 0 && degrees != 180) {
        LOG_ERROR("Refusing invalid image rotation %u degrees",
                  static_cast<unsigned int>(degrees));
        return -1;
    }
    if (!config_loaded) {
        LOG_ERROR("Cannot save image rotation before configuration is loaded");
        return -1;
    }

    cached_image_rotation_degrees = static_cast<uint16_t>(degrees);
    int result = persist_current_config();
    if (result == 0) {
        LOG_INFO("Saved image rotation %u degrees",
                 static_cast<unsigned int>(degrees));
    }
    return result;
}

int config_record_displayed_picture(int next_pic_index)
{
    if (next_pic_index < 1) {
        next_pic_index = 1;
    }

    cached_pic_index = next_pic_index;
    if (cached_dashboard_enabled &&
        cached_dashboard_images_since_display <
            cached_dashboard_images_per_display) {
        ++cached_dashboard_images_since_display;
    }

    return persist_current_config();
}

int config_reset_dashboard_progress(void)
{
    if (cached_dashboard_images_since_display == 0) {
        return 0;
    }

    cached_dashboard_images_since_display = 0;
    return persist_current_config();
}

int config_get_pic_index(void)
{
    return cached_pic_index;
}

int config_save_pic_index(int index)
{
    if (index < 1) {
        index = 1;
    }

    cached_pic_index = index;

    if (!config_loaded) {
        return 0;
    }

    sd_card_t *card = sd_get_by_num(0);
    if (card == nullptr) {
        LOG_ERROR("No SD card is configured");
        return -1;
    }

    FRESULT result = mount_card(card);
    if (result != FR_OK) {
        LOG_ERROR("f_mount error: %s (%d)", FRESULT_str(result), result);
        return -1;
    }

    const nlohmann::json doc = build_config_doc();
    int write_result = write_config(card, doc);
    if (write_result == 0) {
        LOG_INFO("Saved pic index %d to %s", index, CONFIG_PATH);
    }
    return unmount_card(card, write_result);
}
