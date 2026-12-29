/*
 * Minimal in-memory JS/Wasm frontend for Polyglot Astrological Clock OS.
 * Dual-display: ALWAYS enables both hvc0 console (VirtIO/HTIF) and simplefb.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <emscripten.h>

#include "cutils.h"
#include "iomem.h"
#include "virtio.h"
#include "machine.h"

void virt_machine_run(void *opaque);

/* provided in lib_polyglot.js */
extern void console_write(void *opaque, const uint8_t *buf, int len);
extern void console_get_size(int *pw, int *ph);
extern void fb_refresh(void *opaque, void *data,
                       int x, int y, int w, int h, int stride);

static uint8_t console_fifo[2048];
static int console_fifo_windex;
static int console_fifo_rindex;
static int console_fifo_count;
static BOOL console_resize_pending;

static VirtMachine *global_vm;

static int console_read(void *opaque, uint8_t *buf, int len)
{
    int out_len = 0, l;
    (void)opaque;
    len = min_int(len, console_fifo_count);
    console_fifo_count -= len;
    while (len != 0) {
        l = min_int(len, (int)sizeof(console_fifo) - console_fifo_rindex);
        memcpy(buf + out_len, console_fifo + console_fifo_rindex, l);
        len -= l;
        out_len += l;
        console_fifo_rindex += l;
        if (console_fifo_rindex == (int)sizeof(console_fifo))
            console_fifo_rindex = 0;
    }
    return out_len;
}

/* called from JS */
EMSCRIPTEN_KEEPALIVE
void console_queue_char(int c)
{
    if (console_fifo_count < (int)sizeof(console_fifo)) {
        console_fifo[console_fifo_windex] = (uint8_t)c;
        if (++console_fifo_windex == (int)sizeof(console_fifo))
            console_fifo_windex = 0;
        console_fifo_count++;
    }
}

/* called from JS */
EMSCRIPTEN_KEEPALIVE
void display_key_event(int is_down, int key_code)
{
    if (global_vm) {
        vm_send_key_event(global_vm, is_down, (uint16_t)key_code);
    }
}

static void fb_refresh1(FBDevice *fb_dev, void *opaque,
                        int x, int y, int w, int h)
{
    int stride = fb_dev->stride;
    fb_refresh(opaque, fb_dev->fb_data + y * stride + x * 4, x, y, w, h,
               stride);
}

static CharacterDevice *console_init(void)
{
    CharacterDevice *dev;
    console_resize_pending = TRUE;
    dev = mallocz(sizeof(*dev));
    dev->write_data = console_write;
    dev->read_data = console_read;
    return dev;
}

/* Boot directly from in-memory buffers (BIOS, Kernel, Initrd). */
EMSCRIPTEN_KEEPALIVE
void vm_start_mem(uint8_t *bios_buf, int bios_len,
                  uint8_t *kernel_buf, int kernel_len,
                  uint8_t *initrd_buf, int initrd_len,
                  int ram_mb, const char *cmdline,
                  int width, int height)
{
    VirtMachineParams *p;
    VirtMachine *m;

    if (ram_mb < 32) ram_mb = 32;
    if (ram_mb > 64) ram_mb = 64;

    p = mallocz(sizeof(*p));
    virt_machine_set_defaults(p);
    p->rtc_real_time = TRUE;
    p->ram_size = (uint64_t)ram_mb << 20;

    p->files[VM_FILE_BIOS].buf = bios_buf;
    p->files[VM_FILE_BIOS].len = bios_len;
    p->files[VM_FILE_KERNEL].buf = kernel_buf;
    p->files[VM_FILE_KERNEL].len = kernel_len;
    p->files[VM_FILE_INITRD].buf = initrd_buf;
    p->files[VM_FILE_INITRD].len = initrd_len;

    if (cmdline && cmdline[0] != '\0') {
        vm_add_cmdline(p, cmdline);
    }

    /* Always enable hvc0 serial console AND simplefb simultaneously */
    p->console = console_init();
    if (width > 0 && height > 0) {
        p->display_device = strdup("simplefb");
        p->width = width;
        p->height = height;
    }

    m = virt_machine_init(p);
    global_vm = m;
    virt_machine_free_config(p);
    free(p);

    if (m) {
        emscripten_async_call(virt_machine_run, m, 0);
    }
}

#define MAX_EXEC_TOTAL_CYCLE 3000000
#define MAX_EXEC_CYCLE        200000
#define MAX_SLEEP_TIME            10 /* ms */

void virt_machine_run(void *opaque)
{
    VirtMachine *m = opaque;
    int delay = 0, i;
    FBDevice *fb_dev;

    if (m->console_dev && virtio_console_can_write_data(m->console_dev)) {
        /* Leave console_fifo for uart8250/HVC_RISCV_SBI (hvc0 shell input);
         * only send initial console resize event to virtio_console. */
        if (console_resize_pending) {
            int w = 80, h = 24;
            console_get_size(&w, &h);
            virtio_console_resize_event(m->console_dev, w, h);
            console_resize_pending = FALSE;
        }
    }

    fb_dev = m->fb_dev;
    if (fb_dev) {
        fb_dev->refresh(fb_dev, fb_refresh1, NULL);
    }

    i = 0;
    for (;;) {
        delay = virt_machine_get_sleep_duration(m, MAX_SLEEP_TIME);
        if (delay != 0 || i >= MAX_EXEC_TOTAL_CYCLE / MAX_EXEC_CYCLE)
            break;
        virt_machine_interp(m, MAX_EXEC_CYCLE);
        i++;
    }

    if (delay == 0) {
        emscripten_async_call(virt_machine_run, m, 0);
    } else {
        emscripten_async_call(virt_machine_run, m, MAX_SLEEP_TIME);
    }
}
