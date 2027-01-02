#pragma once
enum { REASON_DEFAULT_RST = 0, REASON_SOFT_RESTART = 4, REASON_DEEP_SLEEP_AWAKE = 5, REASON_EXT_SYS_RST = 6 };
bool system_rtc_mem_read(uint8_t word, void *p, uint16_t n);
