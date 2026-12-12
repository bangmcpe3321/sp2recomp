// Borrowed upload slices have the same lifetime as the original upload cache.
// Descriptor/list state changes do not alter source bytes or ring ownership.
#pragma once
#include <cstdint>
#include <cstdlib>
#include "descriptor_input_memo.h"
namespace nx::nvn {
inline uint64_t g_upload_cache_epoch=1;
inline void upload_cache_barrier(){++g_upload_cache_epoch;}
inline bool uniform_cache_lifetime_on(){
    static const bool on=[](){const char* e=std::getenv("NX_UNIFORM_CACHE_LIFETIME");return e&&e[0]=='1';}();
    return on;
}
inline uint64_t uniform_upload_epoch(){return uniform_cache_lifetime_on()?g_upload_cache_epoch:g_descriptor_input_epoch;}
inline bool prepared_upload_lifetime_on(){
    static const bool on=[](){const char* e=std::getenv("NX_PREPARED_UPLOAD_LIFETIME");return e&&e[0]=='1';}();return on;
}
inline uint64_t prepared_upload_epoch(){return prepared_upload_lifetime_on()?g_upload_cache_epoch:g_descriptor_input_epoch;}
}
