#include "json_sample.h"

#include "ff.h"
#include "f_util.h"
#include "hw_config.h"
#include "log.h"
#include "nlohmann/json.hpp"
#include "sd_card.h"

#include <cstring>
#include <string>
#include <vector>

struct saved_wifi_credential_t {
    std::string ssid;
    std::string password;
};

static std::vector<saved_wifi_credential_t> saved_wifi_credentials;
static bool saved_wifi_loaded;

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

static int create_saved_wifi_file(void)
{
    const nlohmann::json initial = {
        {"saved_wifi", nlohmann::json::array()}
    };
    const std::string contents = initial.dump(4) + "\n";

    FIL file;
    FRESULT result = f_open(&file, "save_wifi.json", FA_CREATE_NEW | FA_WRITE);
    if (result != FR_OK) {
        LOG_ERROR("f_open(save_wifi.json) error: %s (%d)",
                  FRESULT_str(result), result);
        return -1;
    }

    UINT bytes_written = 0;
    result = f_write(&file, contents.data(),
                     static_cast<UINT>(contents.size()), &bytes_written);
    bool success = result == FR_OK && bytes_written == contents.size();
    if (!success) {
        LOG_ERROR("f_write(save_wifi.json) failed: %s (%d), wrote %u of %u bytes",
                  FRESULT_str(result), result,
                  static_cast<unsigned int>(bytes_written),
                  static_cast<unsigned int>(contents.size()));
    }

    result = f_close(&file);
    if (result != FR_OK) {
        LOG_ERROR("f_close(save_wifi.json) error: %s (%d)",
                  FRESULT_str(result), result);
        success = false;
    }

    if (success) {
        LOG_INFO("Created save_wifi.json with an empty saved_wifi list");
        return 0;
    }
    return -1;
}

int ensure_saved_wifi_file(void)
{
    saved_wifi_credentials.clear();
    saved_wifi_loaded = false;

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

    FIL file;
    result = f_open(&file, "save_wifi.json", FA_READ);
    if (result == FR_NO_FILE) {
        int create_result = create_saved_wifi_file();
        create_result = unmount_card(card, create_result);
        saved_wifi_loaded = create_result == 0;
        return create_result;
    }
    if (result != FR_OK) {
        LOG_ERROR("f_open(save_wifi.json) error: %s (%d)",
                  FRESULT_str(result), result);
        return unmount_card(card, -1);
    }

    constexpr FSIZE_t max_file_size = 64 * 1024;
    FSIZE_t file_size = f_size(&file);
    if (file_size > max_file_size) {
        LOG_ERROR("save_wifi.json exceeds the %u-byte validation limit",
                  static_cast<unsigned int>(max_file_size));
        result = f_close(&file);
        if (result != FR_OK) {
            LOG_ERROR("f_close(save_wifi.json) error: %s (%d)",
                      FRESULT_str(result), result);
        }
        return unmount_card(card, -1);
    }

    std::string contents(static_cast<size_t>(file_size), '\0');
    bool success = true;
    if (file_size > 0) {
        UINT bytes_read = 0;
        result = f_read(&file, &contents[0], static_cast<UINT>(file_size),
                        &bytes_read);
        if (result != FR_OK || bytes_read != file_size) {
            LOG_ERROR("f_read(save_wifi.json) failed: %s (%d), read %u of %u bytes",
                      FRESULT_str(result), result,
                      static_cast<unsigned int>(bytes_read),
                      static_cast<unsigned int>(file_size));
            success = false;
        }
    }

    result = f_close(&file);
    if (result != FR_OK) {
        LOG_ERROR("f_close(save_wifi.json) error: %s (%d)",
                  FRESULT_str(result), result);
        success = false;
    }
    if (unmount_card(card, success ? 0 : -1) != 0) {
        return -1;
    }

    const nlohmann::json config = nlohmann::json::parse(contents, nullptr, false);
    if (config.is_discarded()) {
        LOG_ERROR("save_wifi.json contains invalid JSON");
        return -1;
    }
    if (!config.is_object() || !config.contains("saved_wifi") ||
        !config["saved_wifi"].is_array()) {
        LOG_ERROR("save_wifi.json must contain a saved_wifi array");
        return -1;
    }

    const auto &saved_wifi = config["saved_wifi"];
    std::vector<saved_wifi_credential_t> loaded_credentials;
    for (size_t i = 0; i < saved_wifi.size(); ++i) {
        const auto &entry = saved_wifi[i];
        if (!entry.is_object() || !entry.contains("ssid") ||
            !entry["ssid"].is_string() || !entry.contains("password") ||
            !entry["password"].is_string()) {
            LOG_ERROR("save_wifi.json entry %u must contain string ssid and password fields",
                      static_cast<unsigned int>(i));
            return -1;
        }
        const auto &password = entry["password"].get_ref<const std::string &>();
        if (!password.empty()) {
            loaded_credentials.push_back({
                entry["ssid"].get_ref<const std::string &>(),
                password
            });
        }
    }

    saved_wifi_credentials.swap(loaded_credentials);
    saved_wifi_loaded = true;
    LOG_INFO("save_wifi.json is valid (%u saved network(s))",
             static_cast<unsigned int>(saved_wifi.size()));
    return 0;
}

int saved_wifi_find_by_ssid(const uint8_t *ssid, size_t ssid_length,
                            size_t *credential_index)
{
    if (!saved_wifi_loaded || !credential_index ||
        (!ssid && ssid_length > 0)) {
        return -1;
    }

    for (size_t i = 0; i < saved_wifi_credentials.size(); ++i) {
        const auto &credential = saved_wifi_credentials[i];
        if (credential.ssid.size() == ssid_length &&
            (ssid_length == 0 ||
             std::memcmp(credential.ssid.data(), ssid, ssid_length) == 0)) {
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
    if (!saved_wifi_loaded || !ssid || !password ||
        credential_index >= saved_wifi_credentials.size()) {
        return -1;
    }

    const auto &credential = saved_wifi_credentials[credential_index];
    if (credential.ssid.size() >= ssid_capacity ||
        credential.password.size() >= password_capacity) {
        return -1;
    }

    std::memcpy(ssid, credential.ssid.data(), credential.ssid.size());
    ssid[credential.ssid.size()] = '\0';
    std::memcpy(password, credential.password.data(),
                credential.password.size());
    password[credential.password.size()] = '\0';
    return 0;
}

int create_sample_json_file(void)
{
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

    const nlohmann::json sample = {
        {"device", "PhotoPainter_RP2350"},
        {"message", "Sample JSON written to the SD card"},
        {"readings", {
            {"temperature_c", 23.5},
            {"battery_voltage_v", 3.7}
        }},
        {"ready", true}
    };
    const std::string contents = sample.dump(2) + "\n";

    FIL file;
    bool success = true;
    result = f_open(&file, "sample.json", FA_CREATE_ALWAYS | FA_WRITE);
    if (result != FR_OK) {
        LOG_ERROR("f_open(sample.json) error: %s (%d)",
                  FRESULT_str(result), result);
        success = false;
    } else {
        UINT bytes_written = 0;
        result = f_write(&file, contents.data(),
                         static_cast<UINT>(contents.size()), &bytes_written);
        if (result != FR_OK || bytes_written != contents.size()) {
            LOG_ERROR("f_write(sample.json) failed: %s (%d), wrote %u of %u bytes",
                      FRESULT_str(result), result,
                      static_cast<unsigned int>(bytes_written),
                      static_cast<unsigned int>(contents.size()));
            success = false;
        }

        result = f_close(&file);
        if (result != FR_OK) {
            LOG_ERROR("f_close(sample.json) error: %s (%d)",
                      FRESULT_str(result), result);
            success = false;
        }
    }

    if (!log_is_active()) {
        result = f_unmount(card->pcName);
        if (result != FR_OK) {
            LOG_ERROR("f_unmount error: %s (%d)", FRESULT_str(result), result);
            success = false;
        }
    }

    if (success) {
        LOG_INFO("Wrote sample.json to the SD card");
        return 0;
    }
    return -1;
}
