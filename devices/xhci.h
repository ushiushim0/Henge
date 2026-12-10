#ifndef HENGEVM_XHCI_H
#define HENGEVM_XHCI_H

#include <pthread.h>

#include "pcie.h"

/* An xHCI USB host controller (xHCI 1.0, 32-byte contexts, INTx) with a USB HID
   boot keyboard on port 1: what Virtualization.framework gives a macOS guest as its
   "Virtual USB Keyboard", and so the keyboard path macOS takes; and on port 2 an
   absolute pointing device (a "tablet", as QEMU's usb-tablet), which puts the pointer
   where a finger touches. Key and pointer changes come from the host UI on any
   thread (hv_xhci_key, hv_xhci_tablet); the CPU thread delivers them (hv_xhci_poll). */
#define HV_XHCI_SLOTS 8
#define HV_XHCI_PORTS 2
#define HV_XHCI_DEVS 2 /* 0 the keyboard (port 1), 1 the tablet (port 2) */
#define HV_XHCI_INTRS 4
#define HV_XHCI_EPS 32 /* device context index 1..31 */
#define HV_XHCI_REPORTS 1024

typedef struct HvXhciRing {
    uint64_t dequeue; /* guest PA of the next TRB */
    int ccs;          /* consumer cycle state */
} HvXhciRing;

typedef struct HvXhci {
    HvPciDev pci;
    HvMachine *m;
    /* operational */
    uint32_t usbcmd, usbsts, dnctrl, config;
    uint64_t dcbaap;
    HvXhciRing cmd;
    int cmd_running;
    uint32_t portsc[HV_XHCI_PORTS];
    /* interrupters and their event rings (macOS's driver wants at least three) */
    struct HvXhciIntr {
        uint32_t iman, imod, erstsz;
        uint64_t erstba, erdp;
        uint64_t seg_base;  /* current event ring segment */
        uint32_t seg_size, seg_index, index;
        int pcs;
    } intr[HV_XHCI_INTRS];
    int slot_used[HV_XHCI_SLOTS + 1];
    int slot_dev[HV_XHCI_SLOTS + 1]; /* 1 + the device a slot was addressed for, or 0 */
    struct HvXhciDev {
        int slot;          /* slot it was addressed in, or 0 */
        HvXhciRing ep[HV_XHCI_EPS];
        int ep_running[HV_XHCI_EPS];
        int configured;
        /* reports waiting for an IN transfer (8 bytes each; the tablet's are 7) */
        uint8_t reports[HV_XHCI_REPORTS][8];
        uint32_t rhead, rtail;
        int tail_moves;    /* the newest waiting report only moves the pointer: a newer move replaces it */
        uint8_t state[8];  /* the current report: keyboard modifiers, reserved, six keys; tablet buttons, x, y */
    } dev[HV_XHCI_DEVS];
    pthread_mutex_t mu;
    uint64_t delivered;
} HvXhci;

HvXhci *hv_xhci_create(HvMachine *m, HvPcie *bus);
/* Any thread: a key went down or up (HID usage page 7 usage, e.g. 4 = A; 0xe0-0xe7 are modifiers). */
void hv_xhci_key(HvXhci *x, uint8_t usage, int down);
/* The same, by Linux input key code (what the host UI produces). */
void hv_xhci_key_linux(HvXhci *x, uint16_t code, int down);
/* Any thread: the tablet's pointer at (x, y), 0..32767 across the screen, with buttons (bit 0 left,
   1 right, 2 middle); wheel and pan in steps (up, right positive). */
void hv_xhci_tablet(HvXhci *x, uint16_t ax, uint16_t ay, uint8_t buttons, int8_t wheel, int8_t pan);
/* CPU thread: hand waiting reports to the guest. */
void hv_xhci_poll(HvXhci *x);

#endif
