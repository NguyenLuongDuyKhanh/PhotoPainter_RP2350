/**
 * Copyright (c) 2022 Raspberry Pi (Trading) Ltd.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <string.h>
#include <time.h>

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"

#include "lwip/dns.h"
#include "lwip/pbuf.h"
#include "lwip/udp.h"
#include "log.h"

typedef struct NTP_T_ {
    ip_addr_t ntp_server_address;
    struct udp_pcb *ntp_pcb;
    async_at_time_worker_t request_worker;
    async_at_time_worker_t resend_worker;
    size_t server_index;
    unsigned int attempts_for_server;
} NTP_T;

static volatile bool __persistent_data(ntp_request_finished) = false;
static volatile bool __persistent_data(ntp_succeeded) = false;
static volatile time_t __persistent_data(ntp_synced_epoch) = 0;
#ifndef NTP_SERVER_NUM
#error NTP_SERVER_NUM must be provided by CMake
#endif
#ifndef NTP_SERVER_0
#error At least one NTP server must be provided by CMake
#endif

static const char *const NTP_servers_list[] = {
#ifdef NTP_SERVER_0
    NTP_SERVER_0,
#endif
#ifdef NTP_SERVER_1
    NTP_SERVER_1,
#endif
#ifdef NTP_SERVER_2
    NTP_SERVER_2,
#endif
#ifdef NTP_SERVER_3
    NTP_SERVER_3,
#endif
#ifdef NTP_SERVER_4
    NTP_SERVER_4,
#endif
#ifdef NTP_SERVER_5
    NTP_SERVER_5,
#endif
#ifdef NTP_SERVER_6
    NTP_SERVER_6,
#endif
#ifdef NTP_SERVER_7
    NTP_SERVER_7,
#endif
#ifdef NTP_SERVER_8
    NTP_SERVER_8,
#endif
#ifdef NTP_SERVER_9
    NTP_SERVER_9,
#endif
#ifdef NTP_SERVER_10
    NTP_SERVER_10,
#endif
#ifdef NTP_SERVER_11
    NTP_SERVER_11,
#endif
#ifdef NTP_SERVER_12
    NTP_SERVER_12,
#endif
#ifdef NTP_SERVER_13
    NTP_SERVER_13,
#endif
#ifdef NTP_SERVER_14
    NTP_SERVER_14,
#endif
#ifdef NTP_SERVER_15
    NTP_SERVER_15,
#endif
};
#define NTP_MSG_LEN 48
#define NTP_PORT 123
#define NTP_DELTA 2208988800 // seconds between 1 Jan 1900 and 1 Jan 1970
#define NTP_TEST_TIME_MS (5 * 1000)
#define NTP_RESEND_TIME_MS (10 * 1000)
#define NTP_ATTEMPTS_PER_SERVER 3

// Called with results of operation
static void ntp_result(NTP_T* state, int status, time_t *result) {
    if (status == 0 && result) {
        struct tm *utc = gmtime(result);
        async_context_remove_at_time_worker(cyw43_arch_async_context(), &state->resend_worker);
        LOG_INFO("%s No more request", NTP_servers_list[state->server_index]);
        LOG_INFO("got ntp response: %02d/%02d/%04d %02d:%02d:%02d", utc->tm_mday, utc->tm_mon + 1, utc->tm_year + 1900,
                 utc->tm_hour, utc->tm_min, utc->tm_sec);
        ntp_synced_epoch = *result;
        ntp_succeeded = true;
        ntp_request_finished = true;
    } else {
        async_context_remove_at_time_worker(cyw43_arch_async_context(), &state->resend_worker);
        if (state->attempts_for_server >= NTP_ATTEMPTS_PER_SERVER) {
            state->server_index++;
            state->attempts_for_server = 0;
        }
        if (state->server_index >= NTP_SERVER_NUM) {
            LOG_ERROR("failed to get time from all NTP servers");
            ntp_request_finished = true;
            return;
        }
        hard_assert(async_context_add_at_time_worker_in_ms(cyw43_arch_async_context(),  &state->request_worker, NTP_TEST_TIME_MS)); // repeat the request in future
        LOG_INFO("Next NTP request to %s in %ds", NTP_servers_list[state->server_index], NTP_TEST_TIME_MS / 1000);
    }
}

// Make an NTP request
static void ntp_request(NTP_T *state) {
    // cyw43_arch_lwip_begin/end should be used around calls into lwIP to ensure correct locking.
    // You can omit them if you are in a callback from lwIP. Note that when using pico_cyw_arch_poll
    // these calls are a no-op and can be omitted, but it is a good practice to use them in
    // case you switch the cyw43_arch type later.
    cyw43_arch_lwip_begin();
    struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, NTP_MSG_LEN, PBUF_RAM);
    uint8_t *req = (uint8_t *) p->payload;
    memset(req, 0, NTP_MSG_LEN);
    req[0] = 0x1b;
    udp_sendto(state->ntp_pcb, p, &state->ntp_server_address, NTP_PORT);
    pbuf_free(p);
    cyw43_arch_lwip_end();
}

// Call back with a DNS result
static void ntp_dns_found(const char *hostname, const ip_addr_t *ipaddr, void *arg) {
    NTP_T *state = (NTP_T*)arg;
    if (ipaddr) {
        state->ntp_server_address = *ipaddr;
        LOG_INFO("ntp address %s", ipaddr_ntoa(ipaddr));
        ntp_request(state);
    } else {
        LOG_ERROR("ntp dns request failed");
        ntp_result(state, -1, NULL);
    }
}

// NTP data received
static void ntp_recv(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *addr, u16_t port) {
    NTP_T *state = (NTP_T*)arg;
    uint8_t mode = pbuf_get_at(p, 0) & 0x7;
    uint8_t stratum = pbuf_get_at(p, 1);

    // Check the result
    if (ip_addr_cmp(addr, &state->ntp_server_address) && port == NTP_PORT && p->tot_len == NTP_MSG_LEN &&
        mode == 0x4 && stratum != 0) {
        uint8_t seconds_buf[4] = {0};
        pbuf_copy_partial(p, seconds_buf, sizeof(seconds_buf), 40);
        uint32_t seconds_since_1900 = seconds_buf[0] << 24 | seconds_buf[1] << 16 | seconds_buf[2] << 8 | seconds_buf[3];
        uint32_t seconds_since_1970 = seconds_since_1900 - NTP_DELTA;
        time_t epoch = seconds_since_1970;
        ntp_result(state, 0, &epoch);
    } else {
        LOG_ERROR("invalid ntp response");
        ntp_result(state, -1, NULL);
    }
    pbuf_free(p);
}

// Called to make a NTP request
static void request_worker_fn(__unused async_context_t *context, async_at_time_worker_t *worker) {
    NTP_T* state = (NTP_T*)worker->user_data;
    hard_assert(async_context_add_at_time_worker_in_ms(cyw43_arch_async_context(), &state->resend_worker, NTP_RESEND_TIME_MS)); // in case UDP request is lost

    state->attempts_for_server++;
    LOG_INFO("Requesting time from %s (attempt %u of %u)", NTP_servers_list[state->server_index],
             state->attempts_for_server, NTP_ATTEMPTS_PER_SERVER);
    int err = dns_gethostbyname(NTP_servers_list[state->server_index], &state->ntp_server_address, ntp_dns_found, state);
    if (err == ERR_OK) {
        ntp_request(state); // Cached DNS result, make NTP request
        
    } else if (err != ERR_INPROGRESS) { // ERR_INPROGRESS means expect a callback
        LOG_ERROR("dns request failed");
        ntp_result(state, -1, NULL);
    }
}

// Called to resend an NTP request if it appears to get lost
static void resend_worker_fn(__unused async_context_t *context, async_at_time_worker_t *worker) {
    NTP_T* state = (NTP_T*)worker->user_data;
    LOG_ERROR("ntp request failed");
    ntp_result(state, -1, NULL);
}

// Perform initialisation
static NTP_T* ntp_init(void) {
    NTP_T *state = (NTP_T*)calloc(1, sizeof(NTP_T));
    if (!state) {
        LOG_ERROR("failed to allocate state");
        return NULL;
    }
    state->ntp_pcb = udp_new_ip_type(IPADDR_TYPE_ANY);
    if (!state->ntp_pcb) {
        LOG_ERROR("failed to create pcb");
        free(state);
        return NULL;
    }
    udp_recv(state->ntp_pcb, ntp_recv, state);
    state->request_worker.do_work = request_worker_fn;
    state->request_worker.user_data = state;
    state->resend_worker.do_work = resend_worker_fn;
    state->resend_worker.user_data = state;
    return state;
}

// Runs ntp test using the supplied network credentials
bool run_ntp_test_with_credentials(const char *ssid, const char *password, time_t *result) {
    LOG_INFO("Successfully include ntp test");

    if (!ssid || !password) {
        LOG_ERROR("Wi-Fi credentials are missing");
        return false;
    }

    ntp_request_finished = false;
    ntp_succeeded = false;
    ntp_synced_epoch = 0;

    // Init wifi
    if (cyw43_arch_init()) {
        LOG_ERROR("failed to initialise");
        return false;
    }

    cyw43_arch_enable_sta_mode();

    if (cyw43_arch_wifi_connect_timeout_ms(ssid, password, CYW43_AUTH_WPA2_AES_PSK, 30000)) {
        LOG_ERROR("failed to connect");
        cyw43_arch_disable_sta_mode();
        cyw43_arch_deinit();
        return false;
    }

    NTP_T *state = ntp_init();
    if (!state) {
        cyw43_arch_disable_sta_mode();
        cyw43_arch_deinit();
        return false;
    }

    hard_assert(async_context_add_at_time_worker_in_ms(cyw43_arch_async_context(),  &state->request_worker, 0)); // make the first request
    while (!ntp_request_finished) {
    
#if PICO_CYW43_ARCH_POLL
        // if you are using pico_cyw43_arch_poll, then you must poll periodically from your
        // main loop (not from a timer interrupt) to check for Wi-Fi driver or lwIP work that needs to be done.
        cyw43_arch_poll();
        // you can poll as often as you like, however if you have nothing else to do you can
        // choose to sleep until either a specified time, or cyw43_arch_poll() has work to do:
        cyw43_arch_wait_for_work_until(at_the_end_of_time);
#else
        // if you are not using pico_cyw43_arch_poll, then WiFI driver and lwIP work
        // is done via interrupt in the background. This sleep is just an example of some (blocking)
        // work you might be doing.
        sleep_ms(1000);
#endif
    }
    cyw43_arch_lwip_begin();
    udp_remove(state->ntp_pcb);
    cyw43_arch_lwip_end();
    free(state);

    // Deinitialize   
    cyw43_arch_disable_sta_mode();
    cyw43_arch_deinit();

    if (!ntp_succeeded) {
        return false;
    }
    if (result) {
        *result = ntp_synced_epoch;
    }
    LOG_INFO("Get time succeeded, exiting run_ntp_test...");
    return true;
}

bool run_ntp_test(time_t *result) {
    return run_ntp_test_with_credentials(WIFI_SSID, WIFI_PASSWORD, result);
}