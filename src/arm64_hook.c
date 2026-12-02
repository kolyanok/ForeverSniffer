/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026
 */
#include "arm64_hook.h"

#if !defined(__APPLE__) || !defined(__aarch64__) || defined(__arm64e__)
#error "arm64_hook requires macOS ARM64, compiled with -arch arm64"
#endif

#include <errno.h>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

enum { PATCH_SIZE = 16, TRAMPOLINE_SIZE = 32 };

static pthread_mutex_t hook_mutex = PTHREAD_MUTEX_INITIALIZER;
static uint8_t *trampoline_page;
static size_t trampoline_page_size;
static size_t trampoline_bytes_used;

static int fail(int code, char *error, size_t capacity, const char *format, ...)
{
    if (error && capacity) {
        va_list arguments;
        va_start(arguments, format);
        vsnprintf(error, capacity, format, arguments);
        va_end(arguments);
    }
    return code;
}

static bool has_scratch_register(uint32_t instruction, bool pair, bool simd)
{
    unsigned base = (instruction >> 5) & 31;
    unsigned target = instruction & 31;
    unsigned second = (instruction >> 10) & 31;
    return base == 16 || (!simd && (target == 16 || (pair && second == 16)));
}

static bool relocatable(uint32_t instruction)
{
    /* NOP, BTI and stack-pointer-based PAC entry hints do not use the PC. */
    if (instruction == 0xd503201f || instruction == 0xd503233f ||
        instruction == 0xd503237f ||
        (instruction & 0xffffff3f) == 0xd503241f)
        return true;

    /* ADD/SUB immediate, including frame setup and stack allocation. */
    if ((instruction & 0x1f000000) == 0x11000000)
        return (instruction & 31) != 16 && ((instruction >> 5) & 31) != 16;

    /* Integer logical shifted-register instructions, including MOV aliases. */
    if ((instruction & 0x1f000000) == 0x0a000000)
        return (instruction & 31) != 16 && ((instruction >> 5) & 31) != 16 &&
               ((instruction >> 16) & 31) != 16;

    /* MOVN/MOVZ/MOVK with immediate operands. */
    if ((instruction & 0x1f800000) == 0x12800000)
        return (instruction & 31) != 16;

    /* Integer or SIMD register pairs, with immediate base-relative offsets. */
    if ((instruction & 0x3a000000) == 0x28000000)
        return !has_scratch_register(instruction, true,
                                     (instruction & (1u << 26)) != 0);

    /* Integer/SIMD loads and stores with unsigned immediate offsets. */
    if ((instruction & 0x3b000000) == 0x39000000)
        return !has_scratch_register(instruction, false,
                                     (instruction & (1u << 26)) != 0);

    /* Unscaled/pre-index/post-index immediate loads and stores. */
    if ((instruction & 0x3b200000) == 0x38000000)
        return !has_scratch_register(instruction, false,
                                     (instruction & (1u << 26)) != 0);

    /* Everything else, including all PC-relative instructions, is rejected. */
    return false;
}

static void absolute_jump(uint8_t output[PATCH_SIZE], const void *destination)
{
    const uint32_t instructions[2] = { 0x58000050, 0xd61f0200 };
    uint64_t address = (uint64_t)(uintptr_t)destination;
    memcpy(output, instructions, sizeof(instructions));
    memcpy(output + sizeof(instructions), &address, sizeof(address));
}

static int reserve_trampoline(uint8_t **result, char *error, size_t capacity)
{
    if (!trampoline_page) {
        long page_size = sysconf(_SC_PAGESIZE);
        if (page_size <= 0)
            return fail(EINVAL, error, capacity, "Cannot determine page size");
        trampoline_page_size = (size_t)page_size;
        void *mapping = mmap(NULL, trampoline_page_size,
                             PROT_READ | PROT_WRITE | PROT_EXEC,
                             MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
        if (mapping == MAP_FAILED)
            return fail(errno, error, capacity, "MAP_JIT allocation failed: %s",
                        strerror(errno));
        trampoline_page = mapping;
    }
    if (trampoline_page_size - trampoline_bytes_used < TRAMPOLINE_SIZE)
        return fail(ENOSPC, error, capacity, "Trampoline page is full");
    *result = trampoline_page + trampoline_bytes_used;
    trampoline_bytes_used += TRAMPOLINE_SIZE;
    return 0;
}

int arm64_hook_install(void *entry, const uint8_t expected[16],
                       void *replacement, void **original,
                       char *error, size_t error_capacity)
{
    if (original)
        *original = NULL;
    if (error && error_capacity)
        error[0] = '\0';
    if (!entry || !expected || !replacement || !original ||
        ((uintptr_t)entry & 3) != 0)
        return fail(EINVAL, error, error_capacity, "Invalid hook arguments");

    int code = pthread_mutex_lock(&hook_mutex);
    if (code)
        return fail(code, error, error_capacity, "Cannot lock hook installer");

    mach_vm_address_t region = (mach_vm_address_t)(uintptr_t)entry;
    mach_vm_size_t region_size = 0;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t info_count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    kern_return_t status = mach_vm_region(mach_task_self(), &region, &region_size,
                                          VM_REGION_BASIC_INFO_64,
                                          (vm_region_info_t)&info, &info_count,
                                          &object);
    if (object != MACH_PORT_NULL)
        mach_port_deallocate(mach_task_self(), object);
    uintptr_t start = (uintptr_t)entry;
    if (status != KERN_SUCCESS || region > start ||
        region_size < PATCH_SIZE || start - region > region_size - PATCH_SIZE ||
        !(info.protection & VM_PROT_READ) ||
        !(info.protection & VM_PROT_EXECUTE)) {
        code = fail(EACCES, error, error_capacity,
                    "Hook entry is not in one readable executable region");
        goto done;
    }

    uint8_t saved[PATCH_SIZE];
    memcpy(saved, entry, PATCH_SIZE);
    if (memcmp(saved, expected, PATCH_SIZE) != 0) {
        code = fail(EINVAL, error, error_capacity, "Hook entry bytes differ");
        goto done;
    }
    for (size_t offset = 0; offset < PATCH_SIZE; offset += sizeof(uint32_t)) {
        uint32_t instruction;
        memcpy(&instruction, saved + offset, sizeof(instruction));
        if (!relocatable(instruction)) {
            code = fail(ENOTSUP, error, error_capacity,
                        "Unsupported entry instruction 0x%08x at +%zu",
                        instruction, offset);
            goto done;
        }
    }

    uint8_t *trampoline = NULL;
    code = reserve_trampoline(&trampoline, error, error_capacity);
    if (code)
        goto done;
    uint8_t jump_back[PATCH_SIZE];
    absolute_jump(jump_back, (uint8_t *)entry + PATCH_SIZE);
    if (pthread_jit_write_protect_supported_np())
        pthread_jit_write_protect_np(0);
    memcpy(trampoline, saved, PATCH_SIZE);
    memcpy(trampoline + PATCH_SIZE, jump_back, PATCH_SIZE);
    sys_icache_invalidate(trampoline, TRAMPOLINE_SIZE);
    if (pthread_jit_write_protect_supported_np())
        pthread_jit_write_protect_np(1);

    size_t page_size = trampoline_page_size;
    mach_vm_address_t page_start = start & ~((uintptr_t)page_size - 1);
    mach_vm_size_t span = ((start + PATCH_SIZE + page_size - 1) &
                          ~((uintptr_t)page_size - 1)) - page_start;
    uintptr_t installer = (uintptr_t)(void *)arm64_hook_install;
    if (installer >= page_start && installer - page_start < span) {
        code = fail(EINVAL, error, error_capacity,
                    "Installer and target share a page; use a separate dylib");
        goto done;
    }
    uint8_t branch[PATCH_SIZE];
    absolute_jump(branch, replacement);
    status = mach_vm_protect(mach_task_self(), page_start, span, FALSE,
                            VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY);
    if (status != KERN_SUCCESS) {
        code = fail(EACCES, error, error_capacity,
                    "Cannot make entry writable: %s", mach_error_string(status));
        goto done;
    }

    *original = trampoline;
    atomic_thread_fence(memory_order_release);
    memcpy(entry, branch, PATCH_SIZE);
    sys_icache_invalidate(entry, PATCH_SIZE);
    status = mach_vm_protect(mach_task_self(), page_start, span, FALSE,
                            info.protection);
    if (status != KERN_SUCCESS) {
        /* The page is still writable. Restore the bytes before reporting. */
        memcpy(entry, saved, PATCH_SIZE);
        sys_icache_invalidate(entry, PATCH_SIZE);
        kern_return_t restore = mach_vm_protect(mach_task_self(), page_start,
                                                span, FALSE, info.protection);
        code = fail(EACCES, error, error_capacity,
                    "Entry bytes restored after protection failure: %s; "
                    "protection restore: %s", mach_error_string(status),
                    mach_error_string(restore));
        goto done;
    }
    code = 0;

done:
    if (code && original) *original = NULL;
    pthread_mutex_unlock(&hook_mutex);
    return code;
}
