// Current-thread CPU time, excluding time spent asleep or waiting for the GPU.
#pragma once
#include <cstdint>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <time.h>
#endif
namespace nx::nvn {
inline bool thread_cpu_ns(uint64_t& ns){
#ifdef _WIN32
    FILETIME created,exited,kernel,user;
    if(!GetThreadTimes(GetCurrentThread(),&created,&exited,&kernel,&user))return false;
    const uint64_t k=(uint64_t(kernel.dwHighDateTime)<<32)|kernel.dwLowDateTime;
    const uint64_t u=(uint64_t(user.dwHighDateTime)<<32)|user.dwLowDateTime;
    if(u>UINT64_MAX-k||u+k>UINT64_MAX/100)return false;
    ns=(u+k)*100;return true;
#else
    timespec t{};if(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t))return false;
    ns=uint64_t(t.tv_sec)*1'000'000'000ull+uint64_t(t.tv_nsec);return true;
#endif
}
}
