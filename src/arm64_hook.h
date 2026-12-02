/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026
 */
#ifndef FOREVER_SNIFFER_ARM64_HOOK_H
#define FOREVER_SNIFFER_ARM64_HOOK_H

#include <stddef.h>
#include <stdint.h>

/*
 * Install before other threads can execute entry. This API does not suspend
 * threads. The replacement must have the original function's complete ABI.
 *
 * All 16 expected bytes must match. Only conservative, position-independent
 * entry instructions are accepted. Both jumps use ABI scratch register x16.
 * Entry instructions using x16 are rejected. The returned trampoline remains
 * allocated until process exit. ARM64e is unsupported.
 * Keep the installer in a separate image from the target (for example, in a
 * dylib) so its executing code cannot share a page made temporarily writable.
 *
 * Returns zero on success, or an errno value with a diagnostic in error.
 * On success, *original points to the callable trampoline. On failure it is
 * NULL. Never unload this implementation while an installed hook is active.
 */
int arm64_hook_install(void *entry, const uint8_t expected[16],
                       void *replacement, void **original,
                       char *error, size_t error_capacity);

#endif
