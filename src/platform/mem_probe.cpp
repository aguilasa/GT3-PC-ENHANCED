/* mem_probe.cpp - whether a block of memory is there to be read
 * (mem_probe.h), through VirtualQuery. */
#include "platform/mem_probe.h"
#include "platform/heap_arena.h"

#include <windows.h>

#include <stdint.h>

bool mem_readable(const void *p, size_t n)
{
    const uintptr_t a = (uintptr_t)p;
    const uintptr_t end = a + (n != 0 ? n : 1);
    if (p == nullptr || end < a)
        return false;
    uint32_t size = 0;
    const uintptr_t arena = (uintptr_t)heap_arena(&size);
    if (a >= arena && end <= arena + size)
        return true;
    const DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                           PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    for (uintptr_t at = a; at < end;) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery((const void *)at, &mbi, sizeof(mbi)) != sizeof(mbi))
            return false;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & readable) == 0 || (mbi.Protect & PAGE_GUARD) != 0)
            return false;
        const uintptr_t next = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
        if (next <= at)
            return false;
        at = next;
    }
    return true;
}
