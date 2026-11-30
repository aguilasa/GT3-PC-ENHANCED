/* mem_probe.h - whether a block of memory is there to be read.
 *
 * The renderer's executor thread reads the game's models a frame after the
 * game drew them.  On the PS2 the DMA read them just as late, and memory
 * reused meanwhile only gave a frame of wrong geometry; here a model
 * overwritten meanwhile (a course loaded over a menu's car) hands over a
 * pointer to an address that is not mapped, and reading it ends the
 * process.  The decoder asks this first and skips what is not there. */
#pragma once

#include <stddef.h>

/* True when every byte of [p, p + n) lies in committed, readable memory: at
 * once inside the game heap's arena (heap_arena.h), else as the system
 * says (a system call: for the rare decode, not for every draw).  n 0: p
 * alone. */
bool mem_readable(const void *p, size_t n);
