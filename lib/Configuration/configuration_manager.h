#ifndef CONFIGURATION_MANAGER_H
#define CONFIGURATION_MANAGER_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Ensure configuration.json exists on the SD card and load it into memory.
 * Creates the file with defaults (empty saved_wifi, ntp_epoch 0, Dashboard
 * enabled, and the build-configured Gallery sleep interval and Dashboard
 * picture cadence) if absent.
 * Returns 0 on success, -1 on error.
 */
int config_init(void);

/**
 * Return the cached NTP epoch stored in configuration.json, or 0 if none.
 * config_init() must have been called first.
 */
time_t config_get_ntp_epoch(void);

/**
 * Persist a new NTP epoch to configuration.json.
 * config_init() must have been called first.
 * Returns 0 on success, -1 on error.
 */
int config_save_ntp_epoch(time_t epoch);

/**
 * Find a saved Wi-Fi credential by SSID.
 * Returns 1 and sets *credential_index if found, 0 if not found, -1 on error.
 * config_init() must have been called first.
 */
int saved_wifi_find_by_ssid(const uint8_t *ssid, size_t ssid_length,
                            size_t *credential_index);

/**
 * Copy the SSID and password for the credential at credential_index into the
 * supplied buffers (each NUL-terminated).
 * Returns 0 on success, -1 on error.
 */
int saved_wifi_get_credentials(size_t credential_index, char *ssid,
                               size_t ssid_capacity, char *password,
                               size_t password_capacity);

/**
 * Add or update a Wi-Fi credential in memory and persist to configuration.json.
 * If an entry with the same SSID already exists it is replaced; otherwise a new
 * entry is appended.  ssid and password must be NUL-terminated C strings.
 * Returns 0 on success, -1 on error.
 */
int config_save_wifi(const char *ssid, const char *password);

/**
 * Remove a saved Wi-Fi credential by SSID and persist to configuration.json.
 * ssid must be a NUL-terminated C string.
 * Returns 0 if removed, 1 if not found, -1 on error.
 */
int config_forget_wifi(const char *ssid);

/**
 * Return the gallery sleep interval in seconds (time the device stays in
 * low-power P-state between pictures). Returns the stored value, or the
 * build-configured default if the field has never been set.
 * config_init() must have been called first.
 */
uint32_t config_get_sleep_interval_s(void);

/**
 * Persist a new gallery sleep interval (seconds) to configuration.json.
 * The value is clamped to [1, 86400].
 * config_init() must have been called first.
 * Returns 0 on success, -1 on error.
 */
int config_save_sleep_interval_s(uint32_t seconds);

/**
 * Return whether the Dashboard is enabled and how many pictures are shown
 * between Dashboard turns.
 * config_init() must have been called first.
 */
int config_get_dashboard_enabled(void);
uint32_t config_get_dashboard_images_per_display(void);
uint32_t config_get_dashboard_images_since_display(void);

/**
 * Return the configured additional image rotation in degrees (0 or 180).
 * config_init() must have been called first.
 */
uint16_t config_get_image_rotation_degrees(void);

/**
 * Persist Gallery and Dashboard settings. A changed Dashboard setting resets
 * the pictures-since-Dashboard counter.
 * dashboard_enabled must be 0 or 1; images_per_display must be positive.
 * Returns 0 on success, -1 on error.
 */
int config_save_gallery_settings(uint32_t sleep_interval_s,
                                 int dashboard_enabled,
                                 uint32_t images_per_display);

/**
 * Persist the additional image rotation (0 or 180 degrees).
 * Returns 0 on success, -1 on invalid input or a storage error.
 */
int config_save_image_rotation_degrees(uint32_t degrees);

/**
 * Record one successfully displayed picture and persist the next picture
 * index. The Dashboard cadence counter is advanced with the same write.
 * Returns 0 on success, -1 on error.
 */
int config_record_displayed_picture(int next_pic_index);

/**
 * Reset the persisted Dashboard cadence counter after a Dashboard turn.
 * Returns 0 on success, -1 on error.
 */
int config_reset_dashboard_progress(void);

/**
 * Return the index of the next image to display (1-based).
 * Returns 1 if the field has never been set.
 * config_init() must have been called first.
 */
int config_get_pic_index(void);

/**
 * Persist the next-image index to configuration.json.
 * index must be >= 1; values < 1 are stored as 1.
 * config_init() must have been called first.
 * Returns 0 on success, -1 on error.
 */
int config_save_pic_index(int index);

#ifdef __cplusplus
}
#endif

#endif
