// Only completed CPU writes to ranges proved disjoint from GPU-written regions.
// This never suppresses the actual write, upload epochs or GPU-write bookkeeping.
#pragma once
#include <cstddef>
#include <cstdlib>
namespace nx::nvn {
inline bool cpu_upload_revalidation_on(){
    static const bool on=[](){const char* e=std::getenv("NX_CPU_UPLOAD_REVALIDATION");return e&&e[0]=='1';}();
    return on;
}
constexpr size_t kCpuUploadRevalidationBudget=4096;
}
