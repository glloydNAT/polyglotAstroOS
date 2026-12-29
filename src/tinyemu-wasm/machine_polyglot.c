/*
 * Minimal stripped machine utilities for Polyglot RISC-V TinyEMU Wasm.
 * Drops x86 (pc_machine_class), SLIRP networking, PCI, and HTTP block streaming.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cutils.h"
#include "iomem.h"
#include "virtio.h"
#include "machine.h"

void __attribute__((format(printf, 1, 2))) vm_error(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

void virt_machine_set_defaults(VirtMachineParams *p)
{
    memset(p, 0, sizeof(*p));
    p->vmc = &riscv_machine_class;
    p->machine_name = strdup("riscv32");
    p->vmc->virt_machine_set_defaults(p);
}

void vm_add_cmdline(VirtMachineParams *p, const char *cmdline)
{
    char *new_cmdline, *old_cmdline;
    if (!cmdline || cmdline[0] == '\0')
        return;
    if (cmdline[0] == '!') {
        new_cmdline = strdup(cmdline + 1);
    } else {
        old_cmdline = p->cmdline;
        if (old_cmdline && old_cmdline[0] != '\0') {
            size_t l = strlen(old_cmdline) + 1 + strlen(cmdline) + 1;
            new_cmdline = malloc(l);
            snprintf(new_cmdline, l, "%s %s", old_cmdline, cmdline);
        } else {
            new_cmdline = strdup(cmdline);
        }
    }
    free(p->cmdline);
    p->cmdline = new_cmdline;
}

VirtMachine *virt_machine_init(const VirtMachineParams *p)
{
    return p->vmc->virt_machine_init(p);
}

void virt_machine_end(VirtMachine *s)
{
    if (s)
        s->vmc->virt_machine_end(s);
}

void virt_machine_free_config(VirtMachineParams *p)
{
    free(p->cfg_filename);
    free(p->machine_name);
    free(p->display_device);
    free(p->cmdline);
    free(p->input_device);
}

/* Stubs for unused VirtIO-PCI paths (RISC-V uses VirtIO-MMIO only). */
#include "pci.h"
PCIDevice *pci_register_device(PCIBus *b, const char *name, int devfn,
                               uint16_t vendor_id, uint16_t device_id,
                               uint8_t revision, uint16_t class_id)
{ (void)b; (void)name; (void)devfn; (void)vendor_id; (void)device_id; (void)revision; (void)class_id; return NULL; }
void pci_device_set_config8(PCIDevice *d, uint8_t addr, uint8_t val) { (void)d; (void)addr; (void)val; }
void pci_device_set_config16(PCIDevice *d, uint8_t addr, uint16_t val) { (void)d; (void)addr; (void)val; }
int pci_add_capability(PCIDevice *d, const uint8_t *buf, int size) { (void)d; (void)buf; (void)size; return -1; }
IRQSignal *pci_device_get_irq(PCIDevice *d, unsigned int irq_num) { (void)d; (void)irq_num; return NULL; }
PhysMemoryMap *pci_device_get_mem_map(PCIDevice *d) { (void)d; return NULL; }
void pci_register_bar(PCIDevice *d, unsigned int bar_num, uint32_t size, int type,
                      void *opaque, PCIBarSetFunc *bar_set)
{ (void)d; (void)bar_num; (void)size; (void)type; (void)opaque; (void)bar_set; }
uint8_t *pci_device_get_dma_ptr(PCIDevice *d, uint64_t addr, BOOL is_rw)
{ (void)d; (void)addr; (void)is_rw; return NULL; }

