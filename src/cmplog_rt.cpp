#include "cmplog.hpp"
#include <cstdlib>
#include <sys/shm.h>

static cmp_log* g_log = nullptr;



__attribute__((constructor))
static void cmplog_init() {
    if (const char* id = getenv(CMPLOG_SHM_ENV)) {
        void* p = shmat(atoi(id), nullptr, 0);
        if (p != (void*)-1) g_log = static_cast<cmp_log*>(p);
    }
}
static inline void logcmp(uint64_t a, uint64_t b, uint8_t sz) {
    if (!g_log) return;
    uint32_t i = g_log->count;
    if (i < CMP_MAX) { g_log->pairs[i] = {a, b, sz}; g_log->count = i + 1; }
}

extern "C" {   // the callbacks MUST keep their unmangled C names
    void __sanitizer_cov_trace_cmp1(uint8_t  a, uint8_t  b){ logcmp(a,b,1); }
    void __sanitizer_cov_trace_cmp2(uint16_t a, uint16_t b){ logcmp(a,b,2); }
    void __sanitizer_cov_trace_cmp4(uint32_t a, uint32_t b){ logcmp(a,b,4); }
    void __sanitizer_cov_trace_cmp8(uint64_t a, uint64_t b){ logcmp(a,b,8); }
    void __sanitizer_cov_trace_const_cmp1(uint8_t  a, uint8_t  b){ logcmp(a,b,1); }
    void __sanitizer_cov_trace_const_cmp2(uint16_t a, uint16_t b){ logcmp(a,b,2); }
    void __sanitizer_cov_trace_const_cmp4(uint32_t a, uint32_t b){ logcmp(a,b,4); }
    void __sanitizer_cov_trace_const_cmp8(uint64_t a, uint64_t b){ logcmp(a,b,8); }
    void __sanitizer_cov_trace_pc_guard(uint32_t*) {}
    void __sanitizer_cov_trace_pc_guard_init(uint32_t*, uint32_t*) {}
    void __sanitizer_cov_trace_switch(uint64_t val, uint64_t* cases){
        uint64_t n = cases[0], bits = cases[1];
        for (uint64_t i = 0; i < n; i++) logcmp(val, cases[2+i], (uint8_t)(bits/8));
    }
}