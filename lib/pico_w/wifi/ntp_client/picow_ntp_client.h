#ifndef _PICOW_NTP_CLIENT_H
#define _PICOW_NTP_CLIENT_H

// Generally you would define your own explicit list of lwIP options
// (see https://www.nongnu.org/lwip/2_1_x/group__lwip__opts.html)
//
// This example uses a common include to avoid repetition
#include "lwipopts_examples_common.h"
void run_ntp_test(void);
void run_ntp_test_with_credentials(const char *ssid, const char *password);

#endif
