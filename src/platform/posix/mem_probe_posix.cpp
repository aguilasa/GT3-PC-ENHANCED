/* mem_probe_posix.cpp - whether a block of memory is there to be read off
 * Windows (mem_probe.h): mincore fails with ENOMEM on a range that is not
 * all mapped. */
#include "platform/mem_probe.h"
#include "platform/heap_arena.h"

#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>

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
    static const uintptr_t page = (uintptr_t)sysconf(_SC_PAGESIZE);
    unsigned char vec[64];
    for (uintptr_t at = a & ~(page - 1); at < end;) {
        uintptr_t len = end - at;
        if (len > page * sizeof(vec))
            len = page * sizeof(vec);
        if (mincore((void *)at, len, vec) != 0)
            return false;
        at += (len + page - 1) & ~(page - 1);
    }
    return true;
}
