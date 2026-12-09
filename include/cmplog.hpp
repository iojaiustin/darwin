#pragma once
#include <cstdint>
constexpr uint32_t CMP_MAX = 16384;
#define CMPLOG_SHM_ENV "__CMPLOG_SHM_ID"
struct cmp_pair { uint64_t a, b; uint8_t size; };
struct cmp_log  { uint32_t count; cmp_pair pairs[CMP_MAX]; };