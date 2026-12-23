#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace gt6_arena207 {

inline bool enabled()
{
    static const bool active=[] {
        char mode[2]{};
        return GetEnvironmentVariableA("GT6_REQ_ARENA_0207",mode,2)==1 && mode[0]=='1';
    }();
    return active;
}

}
