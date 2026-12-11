// SurfaceITHC - Intel Touch Host Controller driver for macOS.
// Hardware sequences ported from quo/ithc-linux (public domain / CC0): ithc-main.c, ithc-regs.c,
// ithc-legacy.c, ithc-dma.c, ithc-hid.c.

#include "SurfaceITHC.hpp"
#include "SurfaceITHCHIDDevice.hpp"
#include "ITHCRegs.h"
#include <IOKit/acpi/IOACPIPlatformDevice.h>
#include <IOKit/IOLib.h>
#include <libkern/OSAtomic.h>
#include <pexpert/pexpert.h>
#include <stdarg.h>

#define super IOService
OSDefineMetaClassAndStructors(SurfaceITHC, IOService)

#define LOG(fmt, ...) logf(fmt, ##__VA_ARGS__)
#define DBG(fmt, ...) do { if (verbose) logf(fmt, ##__VA_ARGS__); } while (0)

#define RX(o) (R_DMA_RX(ITHC_RX_CHANNEL) + (o))

static IOPMPowerState gPowerStates[2] = {
    {kIOPMPowerStateVersion1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {kIOPMPowerStateVersion1, kIOPMPowerOn | kIOPMDeviceUsable, kIOPMPowerOn, kIOPMPowerOn, 0, 0, 0, 0, 0, 0, 0, 0},
};

static bool bootArg(const char *name) {
    int dummy = 0;
    return PE_parse_boot_argn(name, &dummy, sizeof(dummy));
}

void SurfaceITHC::hexdump(const char *tag, const UInt8 *p, UInt32 len, UInt32 max) {
    char line[3 * 64 + 1];
    UInt32 n = len < max ? len : max;
    if (n > 64) n = 64;
    UInt32 o = 0;
    for (UInt32 i = 0; i < n; i++)
        o += snprintf(line + o, sizeof(line) - o, "%02x ", p[i]);
    line[o] = 0;
    logf("%s (%u bytes): %s", tag, len, line);
}

void SurfaceITHC::logf(const char *fmt, ...) {
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line) - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(line) - 2) n = sizeof(line) - 2;
    IOLog("SurfaceITHC: %s\n", line);
    if (!logLock) return;
    line[n++] = '\n';
    IOSimpleLockLock(logLock);
    if (logLen + n > sizeof(logBuf) - 1) {            // keep the newest lines
        UInt32 drop = logLen + n - (sizeof(logBuf) - 1);
        if (drop > logLen) drop = logLen;
        memmove(logBuf, logBuf + drop, logLen - drop);
        logLen -= drop;
    }
    memcpy(logBuf + logLen, line, n);
    logLen += n;
    logBuf[logLen] = 0;
    logDirty = true;
    IOSimpleLockUnlock(logLock);
}

// Publishes the log and a live register snapshot as properties (readable with ioreg, no root needed).
void SurfaceITHC::publishDebug() {
    if (logDirty && logLock) {
        char *copy = (char *)IOMalloc(sizeof(logBuf));
        if (copy) {
            IOSimpleLockLock(logLock);
            memcpy(copy, logBuf, logLen + 1);
            logDirty = false;
            IOSimpleLockUnlock(logLock);
            OSString *s = OSString::withCString(copy);
            if (s) { setProperty("DebugLog", s); s->release(); }
            IOFree(copy, sizeof(logBuf));
        }
    }
    if (mmio) {
        char r[320];
        snprintf(r, sizeof(r), "control=%08x irq_cause=%08x spi_cfg=%08x err=%08x/%08x/%08x rx0 ctl=%02x st=%08x rx1 ctl=%02x st=%08x head=%02x tail=%02x tx ctl=%02x st=%08x spi_cmd st=%08x",
                 rd32(R_CONTROL), rd32(R_IRQ_CAUSE), rd32(R_SPI_CONFIG), rd32(R_ERROR_CONTROL), rd32(R_ERROR_STATUS), rd32(R_ERROR_FLAGS),
                 rd8(R_DMA_RX(0) + RX_CONTROL), rd32(R_DMA_RX(0) + RX_STATUS), rd8(RX(RX_CONTROL)), rd32(RX(RX_STATUS)),
                 rd8(RX(RX_HEAD)), rd8(RX(RX_TAIL)), rd8(R_DMA_TX_CONTROL), rd32(R_DMA_TX_STATUS), rd32(R_SPI_CMD_STATUS));
        OSString *s = OSString::withCString(r);
        if (s) { setProperty("LiveRegs", s); s->release(); }
    }
    setProperty("Interrupts", irqCount, 32);
    setProperty("SetFeatureRequests", setFeatCount, 32);
    setProperty("GetFeatureRequests", getFeatCount, 32);
    setProperty("OutputReports", outCount, 32);
    setProperty("RxReceived", numReceived, 32);
    updateStats();
}

// ---------------------------------------------------------------- register helpers

bool SurfaceITHC::wait32(UInt32 o, UInt32 mask, UInt32 val, const char *what) {
    for (int i = 0; i < 5000; i++) {           // 5000 x 200us = 1s, like readl_poll_timeout
        if ((rd32(o) & mask) == val) return true;
        IODelay(200);
    }
    LOG("timeout waiting for %s (reg 0x%04x = 0x%08x, mask 0x%08x, want 0x%08x)", what, o, rd32(o), mask, val);
    return false;
}

bool SurfaceITHC::wait8(UInt32 o, UInt8 mask, UInt8 val, const char *what) {
    for (int i = 0; i < 5000; i++) {
        if ((rd8(o) & mask) == val) return true;
        IODelay(200);
    }
    LOG("timeout waiting for %s (reg 0x%04x = 0x%02x, mask 0x%02x, want 0x%02x)", what, o, rd8(o), mask, val);
    return false;
}

void SurfaceITHC::logRegs(const char *where) {
    LOG("[%s] control=%08x irq_cause=%08x spi_cfg=%08x err=%08x/%08x/%08x rx1 ctl=%02x st=%08x head=%02x tail=%02x tx ctl=%02x st=%08x ltr=%08x",
        where, rd32(R_CONTROL), rd32(R_IRQ_CAUSE), rd32(R_SPI_CONFIG),
        rd32(R_ERROR_CONTROL), rd32(R_ERROR_STATUS), rd32(R_ERROR_FLAGS),
        rd8(RX(RX_CONTROL)), rd32(RX(RX_STATUS)), rd8(RX(RX_HEAD)), rd8(RX(RX_TAIL)),
        rd8(R_DMA_TX_CONTROL), rd32(R_DMA_TX_STATUS), rd32(R_LTR_CONFIG));
}

// ---------------------------------------------------------------- hardware control

void SurfaceITHC::powerOnTouchIC() {
    // PCI D0
    UInt8 pm = 0;
    if (pci->findPCICapability(kIOPCIPowerManagementCapability, &pm) && pm) {
        UInt16 pmcsr = pci->configRead16((UInt8)(pm + 4));
        if (pmcsr & 3) {
            LOG("PCI device in D%u, switching to D0", pmcsr & 3);
            pci->configWrite16((UInt8)(pm + 4), (UInt16)(pmcsr & ~3));
            IOSleep(10);
        }
    }
    // ACPI _PS0 on THC0 drives the touch IC power/reset GPIOs (SSDT RTD3) and is a no-op if already on.
    IOACPIPlatformDevice *acpi = OSDynamicCast(IOACPIPlatformDevice, pci->getProperty("acpi-device"));
    if (!acpi) {
        LOG("no ACPI companion for THC, skipping _PS0");
        return;
    }
    UInt32 psc = 0xff;
    if (acpi->evaluateInteger("_PSC", &psc) == kIOReturnSuccess)
        LOG("ACPI _PSC = %u", psc);
    IOReturn r = acpi->evaluateObject("_PS0");
    LOG("ACPI _PS0 -> 0x%x", r);
    if (r == kIOReturnSuccess && psc == 3)
        IOSleep(100);
}

void SurfaceITHC::disableInterrupts() {
    wr32(R_ERROR_CONTROL, 0);
    bits8(R_SPI_CMD_CONTROL, SPI_CMD_CONTROL_IRQ, 0);
    for (int ch = 0; ch < 2; ch++)
        bits8(R_DMA_RX(ch) + RX_CONTROL, DMA_RX_CONTROL_IRQ_UNKNOWN_1 | DMA_RX_CONTROL_IRQ_ERROR |
              DMA_RX_CONTROL_IRQ_READY | DMA_RX_CONTROL_IRQ_DATA, 0);
    bits8(R_DMA_TX_CONTROL, DMA_TX_CONTROL_IRQ, 0);
}

void SurfaceITHC::clearInterrupts() {
    wr32(R_ERROR_FLAGS, 0xffffffff);
    wr32(R_ERROR_STATUS, ERROR_STATUS_DMA | ERROR_STATUS_SPI);
    wr32(R_SPI_CMD_STATUS, SPI_CMD_STATUS_DONE | SPI_CMD_STATUS_ERROR);
    for (int ch = 0; ch < 2; ch++)
        wr32(R_DMA_RX(ch) + RX_STATUS, DMA_RX_STATUS_ERROR | DMA_RX_STATUS_READY | DMA_RX_STATUS_HAVE_DATA);
    wr32(R_DMA_TX_STATUS, DMA_TX_STATUS_DONE | DMA_TX_STATUS_ERROR | DMA_TX_STATUS_UNKNOWN_2);
}

void SurfaceITHC::hwDisable() {
    bits32(R_CONTROL, CONTROL_QUIESCE, CONTROL_QUIESCE);
    wait32(R_CONTROL, CONTROL_IS_QUIESCED, CONTROL_IS_QUIESCED, "quiesce");
    bits32(R_CONTROL, CONTROL_NRESET, 0);
    bits8(R_SPI_CMD_CONTROL, SPI_CMD_CONTROL_SEND, 0);
    bits8(R_DMA_TX_CONTROL, DMA_TX_CONTROL_SEND, 0);
    bits8(R_DMA_RX(0) + RX_CONTROL, DMA_RX_CONTROL_ENABLE, 0);
    bits8(R_DMA_RX(1) + RX_CONTROL, DMA_RX_CONTROL_ENABLE, 0);
    disableInterrupts();
    clearInterrupts();
}

static void calcLTR(UInt64 ns, unsigned *val, unsigned *scale) {
    unsigned s = 0;
    UInt64 v = ns;
    while (v > 0x3ff) { s++; v >>= 5; }
    if (s > 5) { s = 5; v = 0x3ff; }
    *val = (unsigned)v;
    *scale = s;
}

void SurfaceITHC::setLTR(UInt64 activeNs, UInt64 idleNs) {
    unsigned av, as, iv, is;
    calcLTR(activeNs, &av, &as);
    calcLTR(idleNs, &iv, &is);
    wr32(R_LTR_CONFIG, LTR_CONFIG_ENABLE_ACTIVE | LTR_CONFIG_ENABLE_IDLE | LTR_CONFIG_APPLY |
         LTR_CONFIG_ACTIVE_LTR_SCALE(as) | LTR_CONFIG_ACTIVE_LTR_VALUE(av) |
         LTR_CONFIG_IDLE_LTR_SCALE(is) | LTR_CONFIG_IDLE_LTR_VALUE(iv));
}

bool SurfaceITHC::setSpiConfig(UInt8 clkdiv, bool clkdiv8, UInt8 readMode, UInt8 writeMode) {
    if (clkdiv == 0 || clkdiv > 7 || readMode > SPI_MODE_QUAD || writeMode > SPI_MODE_QUAD) {
        LOG("invalid SPI config clkdiv=%u read=%u write=%u", clkdiv, readMode, writeMode);
        return false;
    }
    LOG("SPI: %u Hz, read mode %u, write mode %u", 125000000u / (clkdiv * (clkdiv8 ? 8 : 1)), readMode, writeMode);
    bits32(R_SPI_CONFIG,
           SPI_CONFIG_READ_MODE(0xff) | SPI_CONFIG_READ_CLKDIV(0xff) | SPI_CONFIG_WRITE_MODE(0xff) |
           SPI_CONFIG_WRITE_CLKDIV(0xff) | SPI_CONFIG_CLKDIV_8,
           SPI_CONFIG_READ_MODE(readMode) | SPI_CONFIG_READ_CLKDIV(clkdiv) | SPI_CONFIG_WRITE_MODE(writeMode) |
           SPI_CONFIG_WRITE_CLKDIV(clkdiv) | (clkdiv8 ? SPI_CONFIG_CLKDIV_8 : 0));
    return true;
}

bool SurfaceITHC::spiCommand(UInt8 cmd, UInt32 offset, UInt32 size, void *data) {
    if (size > 64) return false;
    if (!wait32(R_SPI_CMD_STATUS, SPI_CMD_STATUS_BUSY, 0, "spi idle")) return false;
    wr32(R_SPI_CMD_STATUS, SPI_CMD_STATUS_DONE | SPI_CMD_STATUS_ERROR);
    wr8(R_SPI_CMD_CODE, cmd);
    wr16(R_SPI_CMD_SIZE, (UInt16)size);
    wr32(R_SPI_CMD_OFFSET, offset);
    UInt32 *p = (UInt32 *)data, n = (size + 3) / 4;
    for (UInt32 i = 0; i < n; i++) wr32(R_SPI_CMD_DATA + 4 * i, p[i]);
    bits8(R_SPI_CMD_CONTROL, SPI_CMD_CONTROL_SEND, SPI_CMD_CONTROL_SEND);
    if (!wait32(R_SPI_CMD_STATUS, SPI_CMD_STATUS_BUSY, 0, "spi done")) return false;
    UInt32 st = rd32(R_SPI_CMD_STATUS);
    if ((st & (SPI_CMD_STATUS_DONE | SPI_CMD_STATUS_ERROR)) != SPI_CMD_STATUS_DONE) {
        LOG("SPI command %u failed, status 0x%08x", cmd, st);
        return false;
    }
    if (rd16(R_SPI_CMD_SIZE) != size) {
        LOG("SPI command %u size mismatch %u != %u", cmd, rd16(R_SPI_CMD_SIZE), size);
        return false;
    }
    for (UInt32 i = 0; i < n; i++) p[i] = rd32(R_SPI_CMD_DATA + 4 * i);
    wr32(R_SPI_CMD_STATUS, SPI_CMD_STATUS_DONE | SPI_CMD_STATUS_ERROR);
    return true;
}

bool SurfaceITHC::setTouchEnabled(bool enable) {
    UInt32 x = touchCfg = (touchCfg & ~(UInt32)DEVCFG_TOUCH_MASK) | DEVCFG_TOUCH_HID_REPORT_ENABLE |
                          (enable ? DEVCFG_TOUCH_ENABLE | DEVCFG_TOUCH_POWER_STATE(3) : 0);
    return spiCommand(SPI_CMD_CODE_WRITE, offsetof(ITHCDeviceConfig, touch_cfg), sizeof(x), &x);
}

bool SurfaceITHC::legacyInit() {
    setSpiConfig(2, true, SPI_MODE_SINGLE, SPI_MODE_SINGLE);
    bits32(R_DMA_RX(0) + RX_INIT_UNKNOWN, INIT_UNKNOWN_31, INIT_UNKNOWN_31);

    // take the touch device out of reset
    bits32(R_CONTROL, CONTROL_QUIESCE, 0);
    if (!wait32(R_CONTROL, CONTROL_IS_QUIESCED, 0, "unquiesce")) return false;
    for (int retries = 0;; retries++) {
        bits32(R_CONTROL, CONTROL_NRESET, CONTROL_NRESET);
        if (wait32(R_IRQ_CAUSE, 0xf, 2, "irq_cause==2")) break;
        if (retries > 5) {
            LOG("failed to reset touch device, irq_cause = 0x%08x", rd32(R_IRQ_CAUSE));
            return false;
        }
        LOG("invalid irq_cause, retrying reset");
        bits32(R_CONTROL, CONTROL_NRESET, 0);
        IOSleep(1000);
    }
    logRegs("out of reset");
    wait32(R_DMA_RX(0) + RX_STATUS, DMA_RX_STATUS_READY, DMA_RX_STATUS_READY, "rx0 ready");

    UInt32 spiCfg = 0;
    for (int retries = 0;; retries++) {
        ITHCDeviceConfig cfg;
        bzero(&cfg, sizeof(cfg));
        if (!spiCommand(SPI_CMD_CODE_READ, 0, sizeof(cfg), &cfg)) return false;
        UInt32 *p = (UInt32 *)&cfg;
        LOG("config: %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x",
            p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9], p[10], p[11], p[12], p[13], p[14], p[15]);
        if (cfg.device_id == DEVCFG_DEVICE_ID_TIC) {
            spiCfg = cfg.spi_config;
            vendorID = cfg.vendor_id;
            productID = cfg.product_id;
            productRev = cfg.revision;
            maxRx = DEVCFG_DMA_RX_SIZE(cfg.dma_buf_sizes);
            maxTx = DEVCFG_DMA_TX_SIZE(cfg.dma_buf_sizes);
            touchCfg = cfg.touch_cfg;
            OSData *d = OSData::withBytes(&cfg, sizeof(cfg));
            if (d) { setProperty("TouchConfig", d); d->release(); }
            break;
        }
        if (retries > 10) {
            LOG("failed to read config, unknown device ID 0x%08x", cfg.device_id);
            return false;
        }
        LOG("failed to read config, retrying");
        IOSleep(100);
    }
    LOG("touch IC %04x:%04x rev %u, max rx %u, max tx %u, spi_cfg 0x%08x", vendorID, productID, productRev, maxRx, maxTx, spiCfg);
    if (!setSpiConfig(DEVCFG_SPI_CLKDIV(spiCfg), (spiCfg & DEVCFG_SPI_CLKDIV_8) != 0,
                      (spiCfg & DEVCFG_SPI_SUPPORTS_QUAD) ? SPI_MODE_QUAD :
                      (spiCfg & DEVCFG_SPI_SUPPORTS_DUAL) ? SPI_MODE_DUAL : SPI_MODE_SINGLE,
                      SPI_MODE_SINGLE))
        return false;
    if (!setTouchEnabled(true)) {
        LOG("failed to enable touch device");
        return false;
    }
    logRegs("touch enabled");
    return true;
}

// ---------------------------------------------------------------- DMA

bool SurfaceITHC::allocBuffer(ITHCDMABuffer &b, UInt32 size) {
    b.md = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task, kIODirectionInOut | kIOMemoryPhysicallyContiguous,
                                                            size, 0x00000000FFFFF000ULL);
    if (!b.md) return false;
    if (b.md->prepare() != kIOReturnSuccess) { b.md->release(); b.md = nullptr; return false; }
    b.vaddr = (UInt8 *)b.md->getBytesNoCopy();
    bzero(b.vaddr, size);
    b.dma = IODMACommand::withSpecification(kIODMACommandOutputHost64, 64, 0, IODMACommand::kMapped, 0, 1);
    if (!b.dma || b.dma->setMemoryDescriptor(b.md) != kIOReturnSuccess) return false;
    UInt64 off = 0;
    IODMACommand::Segment64 seg;
    UInt32 nseg = 1;
    if (b.dma->gen64IOVMSegments(&off, &seg, &nseg) != kIOReturnSuccess || nseg != 1 || seg.fLength < size) {
        LOG("DMA buffer of %u bytes is not contiguous (segments %u, first %llu)", size, nseg, seg.fLength);
        return false;
    }
    b.iova = seg.fIOVMAddr;
    b.size = size;
    if (b.iova & (ITHC_PAGE - 1)) { LOG("DMA buffer not page aligned"); return false; }
    return true;
}

void SurfaceITHC::freeBuffer(ITHCDMABuffer &b) {
    if (b.dma) { b.dma->clearMemoryDescriptor(); b.dma->release(); b.dma = nullptr; }
    if (b.md) { b.md->complete(); b.md->release(); b.md = nullptr; }
    b.vaddr = nullptr; b.iova = 0; b.size = 0;
}

bool SurfaceITHC::allocDMA() {
    rxPages = (maxRx + ITHC_PAGE - 1) / ITHC_PAGE;
    txPages = (maxTx + ITHC_PAGE - 1) / ITHC_PAGE;
    if (rxPages == 0 || rxPages > 16 || txPages == 0 || txPages > 16) {
        LOG("unsupported buffer sizes rx %u tx %u", maxRx, maxTx);
        return false;
    }
    UInt32 rxPrdBytes = (ITHC_NUM_RX_BUF * rxPages * sizeof(ITHCPRD) + ITHC_PAGE - 1) & ~(ITHC_PAGE - 1);
    UInt32 txPrdBytes = (txPages * sizeof(ITHCPRD) + ITHC_PAGE - 1) & ~(ITHC_PAGE - 1);
    if (!allocBuffer(rxPrds, rxPrdBytes) || !allocBuffer(txPrds, txPrdBytes) || !allocBuffer(txBuf, txPages * ITHC_PAGE)) {
        freeDMA();
        return false;
    }
    for (int i = 0; i < ITHC_NUM_RX_BUF; i++)
        if (!allocBuffer(rxBufs[i], rxPages * ITHC_PAGE)) { freeDMA(); return false; }
    dmaAllocated = true;
    LOG("DMA: %u rx buffers x %u pages, tx %u pages, rx prds @0x%llx", ITHC_NUM_RX_BUF, rxPages, txPages, rxPrds.iova);
    return true;
}

void SurfaceITHC::freeDMA() {
    dmaAllocated = false;
    freeBuffer(rxPrds);
    freeBuffer(txPrds);
    freeBuffer(txBuf);
    for (int i = 0; i < ITHC_NUM_RX_BUF; i++) freeBuffer(rxBufs[i]);
}

void SurfaceITHC::rxPut(UInt32 idx) {
    ITHCPRD *prd = (ITHCPRD *)rxPrds.vaddr + idx * rxPages;
    for (UInt32 p = 0; p < rxPages; p++) {
        prd[p].addr = (rxBufs[idx].iova + (UInt64)p * ITHC_PAGE) >> 10;
        prd[p].size = ITHC_PAGE;
        prd[p].unused = 0;
    }
    prd[rxPages - 1].size |= PRD_FLAG_END;
    __sync_synchronize();
}

UInt32 SurfaceITHC::rxGet(UInt32 idx) {
    __sync_synchronize();
    ITHCPRD *prd = (ITHCPRD *)rxPrds.vaddr + idx * rxPages;
    UInt32 size = 0;
    for (UInt32 p = 0; p < rxPages; p++) {
        UInt32 s = prd[p].size;
        size += s & PRD_SIZE_MASK;
        if (s & PRD_FLAG_END) break;
        if ((s & PRD_SIZE_MASK) != ITHC_PAGE) { DBG("truncated prd"); break; }
    }
    return size;
}

void SurfaceITHC::rxInitRegs() {
    wr8(RX(RX_CONTROL2), DMA_RX_CONTROL2_RESET);
    wr64(RX(RX_ADDR), rxPrds.iova);
    wr8(RX(RX_NUM_BUFS), ITHC_NUM_RX_BUF - 1);
    wr8(RX(RX_NUM_PRDS), (UInt8)(rxPages - 1));
    UInt8 head = rd8(RX(RX_HEAD));
    if (head) LOG("rx head is nonzero (%u)", head);
    for (UInt32 i = 0; i < ITHC_NUM_RX_BUF; i++) rxPut(i);
    wr8(RX(RX_TAIL), head ^ DMA_RX_WRAP_FLAG);
    numReceived = 0;
}

void SurfaceITHC::txInitRegs() {
    wr64(R_DMA_TX_ADDR, txPrds.iova);
    wr8(R_DMA_TX_NUM_PRDS, (UInt8)(txPages - 1));
}

bool SurfaceITHC::txSend(UInt32 code, const void *data, UInt32 size) {
    UInt32 padded = (size + 3) & ~3u;
    UInt32 total = 8 + padded;
    if (!dmaAllocated || total > txBuf.size || total > ITHC_PAGE) return false;
    UInt32 *h = (UInt32 *)txBuf.vaddr;
    h[0] = code;
    h[1] = size;
    bzero(h + 2, padded);
    if (size) memcpy(h + 2, data, size);
    ITHCPRD *prd = (ITHCPRD *)txPrds.vaddr;
    prd->addr = txBuf.iova >> 10;
    prd->size = total | PRD_FLAG_END;
    prd->unused = 0;
    __sync_synchronize();
    bits8(R_DMA_TX_CONTROL, DMA_TX_CONTROL_SEND, DMA_TX_CONTROL_SEND);
    bool ok = wait8(R_DMA_TX_CONTROL, DMA_TX_CONTROL_SEND, 0, "tx send");
    wr32(R_DMA_TX_STATUS, DMA_TX_STATUS_DONE);
    DBG("tx code %u size %u -> %d", code, size, ok);
    return ok;
}

// ---------------------------------------------------------------- init

bool SurfaceITHC::hwInit() {
    logRegs("before init");
    bool wasEnabled = (rd32(R_CONTROL) & CONTROL_NRESET) != 0;
    hwDisable();
    if (!wait32(R_CONTROL, CONTROL_READY, CONTROL_READY, "controller ready")) return false;
    if (wasEnabled) IOSleep(100);
    setLTR(50 * 1000ULL, 100 * 1000 * 1000ULL);
    if (!legacyInit()) return false;
    if (!dmaAllocated && !allocDMA()) return false;
    rxInitRegs();
    txInitRegs();
    bits8(RX(RX_CONTROL), DMA_RX_CONTROL_ENABLE | DMA_RX_CONTROL_IRQ_ERROR | DMA_RX_CONTROL_IRQ_DATA,
          DMA_RX_CONTROL_ENABLE | DMA_RX_CONTROL_IRQ_ERROR | DMA_RX_CONTROL_IRQ_DATA);
    wait32(RX(RX_STATUS), DMA_RX_STATUS_ENABLED, DMA_RX_STATUS_ENABLED, "rx enabled");
    logRegs("dma enabled");
    running = true;
    return true;
}

bool SurfaceITHC::fetchReportDescriptor() {
    static const UInt8 zero8[8] = {0};
    for (int retries = 0; retries < 7; retries++) {
        IOLockLock(hwLock);
        bool ok = running && txSend(TX_CODE_GET_REPORT_DESCRIPTOR, zero8, sizeof(zero8));
        IOLockUnlock(hwLock);
        if (!ok) { LOG("failed to send report descriptor request"); return false; }
        for (int t = 0; t < 100 && !repDesc; t++) {
            processRx();
            if (!repDesc) IOSleep(2);
        }
        if (repDesc) return true;
        LOG("no report descriptor yet, retrying");
    }
    return false;
}

void SurfaceITHC::initThunk(thread_call_param_t p0, thread_call_param_t) {
    ((SurfaceITHC *)p0)->initThread();
}

void SurfaceITHC::initThread() {
    if (stopping) return;
    if (hid) powerOnTouchIC();   // re-init after wake or a device reset request
    IOLockLock(hwLock);
    running = false;
    resetPending = false;
    bool ok = hwInit();
    if (!ok) {
        hwDisable();
        running = false;
    }
    IOLockUnlock(hwLock);
    if (!ok) {
        LOG("initialization FAILED");
        setProperty("Status", "init failed");
        publishDebug();
        return;
    }
    if (!hid) {
        if (!fetchReportDescriptor()) {
            LOG("could not read the HID report descriptor");
            setProperty("Status", "no report descriptor");
            return;
        }
        LOG("report descriptor: %u bytes", repDesc->getLength());
        setProperty("ReportDescriptor", repDesc);
        if (irqSource) irqSource->enable();
        if (pollTimer) pollTimer->setTimeoutMS(pollMs);

        SurfaceITHCHIDDevice *dev = OSTypeAlloc(SurfaceITHCHIDDevice);
        if (!dev || !dev->initWithOwner(this) || !dev->attach(this)) {
            LOG("failed to create HID device");
            OSSafeReleaseNULL(dev);
            return;
        }
        if (!dev->start(this)) {
            LOG("failed to start HID device");
            dev->detach(this);
            dev->release();
            return;
        }
        hid = dev;
        LOG("HID device published (%04x:%04x)", vendorID, productID);
    }
    setProperty("Status", "running");
    updateStats();
    publishDebug();
}

// ---------------------------------------------------------------- data path

void SurfaceITHC::processRx() {
    for (int guard = 0; guard < ITHC_NUM_RX_BUF * 2; guard++) {
        IOBufferMemoryDescriptor *deliver = nullptr;
        IOLockLock(hwLock);
        if (!running || !dmaAllocated) { IOLockUnlock(hwLock); return; }
        UInt8 headWrap = rd8(RX(RX_HEAD));
        UInt32 n = numReceived;
        UInt8 tail = (UInt8)(n % ITHC_NUM_RX_BUF);
        UInt8 tailWrap = tail | (((n / ITHC_NUM_RX_BUF) & 1) ? 0 : DMA_RX_WRAP_FLAG);
        wr8(RX(RX_TAIL), tailWrap);
        if (tailWrap == (headWrap ^ DMA_RX_WRAP_FLAG)) { IOLockUnlock(hwLock); return; }

        UInt32 len = rxGet(tail);
        numReceived = n + 1;
        const UInt8 *buf = rxBufs[tail].vaddr;
        const UInt32 *hdr = (const UInt32 *)buf;
        if (len < RX_HEADER_SIZE || len > rxBufs[tail].size || len != RX_HEADER_SIZE + hdr[1]) {
            if (badCount++ < 20) hexdump("invalid rx data", buf, len > rxBufs[tail].size ? 0 : len, 64);
        } else {
            const UInt8 *data = buf + RX_HEADER_SIZE;
            UInt32 dsize = hdr[1];
            switch (hdr[0]) {
            case RX_CODE_RESET:
                LOG("touch device requested a reset");
                resetPending = true;
                break;
            case RX_CODE_REPORT_DESCRIPTOR:
                if (dsize > 8 && !repDesc) repDesc = OSData::withBytes(data + 8, dsize - 8);
                break;
            case RX_CODE_INPUT_REPORT:
                inputCount++;
                if (verbose && inputCount <= 32) hexdump("input", data, dsize, 32);
                if (hid && dsize) {
                    if (rawMode) {
                        deliver = IOBufferMemoryDescriptor::withBytes(data, dsize, kIODirectionNone);
                    } else if (dsize >= 6 && data[0] == 0x40) {
                        UInt8 r[6] = {0x01, (UInt8)(data[1] & 1), data[2], data[3], data[4], data[5]};
                        deliver = IOBufferMemoryDescriptor::withBytes(r, sizeof(r), kIODirectionNone);
                    }
                }
                break;
            case RX_CODE_FEATURE_REPORT:
                if (featBuf && !featDone) {
                    UInt32 c = dsize < featLen ? dsize : featLen;
                    memcpy(featBuf, data, c);
                    featLen = c;
                    featDone = true;
                } else {
                    DBG("unexpected feature report (%u bytes)", dsize);
                }
                break;
            default:
                if (badCount++ < 20) LOG("unknown rx code %u (size %u)", hdr[0], dsize);
                break;
            }
        }
        rxPut(tail);
        IOLockUnlock(hwLock);

        if (deliver) {
            hid->handleReport(deliver, kIOHIDReportTypeInput);
            deliver->release();
        }
    }
}

void SurfaceITHC::serviceDevice() {
    IOLockLock(hwLock);
    if (!running) { IOLockUnlock(hwLock); return; }
    UInt32 err = rd32(R_ERROR_FLAGS);
    if (err) {
        wr32(R_ERROR_FLAGS, err);
        if (errorCount++ < 20) LOG("error flags 0x%08x%s", err, (err & ERROR_FLAG_DMA_RX_TIMEOUT) ? " (DMA RX timeout)" : "");
    }
    wr32(RX(RX_STATUS), DMA_RX_STATUS_ERROR | DMA_RX_STATUS_READY | DMA_RX_STATUS_HAVE_DATA);
    IOLockUnlock(hwLock);
    processRx();
    if (resetPending && !stopping && initCall) {
        resetPending = false;
        thread_call_enter(initCall);
    }
}

void SurfaceITHC::interruptOccurred(IOInterruptEventSource *, int) {
    irqCount++;
    serviceDevice();
}

void SurfaceITHC::pollTimerFired(IOTimerEventSource *) {
    UInt32 before = inputCount;
    serviceDevice();
    if (usePolling)
        pollMs = (inputCount != before) ? 8 : (pollMs + 4 > 100 ? 100 : pollMs + 4);
    else
        pollMs = 250;   // safety net only; the MSI does the real work
    if ((inputCount >> 8) != (before >> 8) || (inputCount && !before)) updateStats();
    publishDebug();
    if (!stopping) pollTimer->setTimeoutMS(pollMs);
}

void SurfaceITHC::updateStats() {
    setProperty("InputReports", inputCount, 32);
    setProperty("Errors", errorCount, 32);
    setProperty("BadPackets", badCount, 32);
}

// ---------------------------------------------------------------- HID requests

IOReturn SurfaceITHC::hidGetFeature(UInt8 reportID, UInt8 *buf, UInt32 *len) {
    getFeatCount++;
    IOLockLock(featureLock);
    IOLockLock(hwLock);
    if (!running) { IOLockUnlock(hwLock); IOLockUnlock(featureLock); return kIOReturnNotReady; }
    featBuf = buf;
    featLen = *len;
    featDone = false;
    bool ok = txSend(TX_CODE_GET_FEATURE, &reportID, 1);
    IOLockUnlock(hwLock);
    for (int t = 0; ok && t < 500 && !featDone; t++) {
        processRx();
        if (!featDone) IOSleep(2);
    }
    IOLockLock(hwLock);
    bool done = featDone;
    UInt32 got = featLen;
    featBuf = nullptr;
    featDone = false;
    IOLockUnlock(hwLock);
    IOLockUnlock(featureLock);
    DBG("get feature 0x%02x -> %s, %u bytes", reportID, done ? "ok" : "timeout", got);
    if (!done) return ok ? kIOReturnTimeout : kIOReturnIOError;
    *len = got;
    return kIOReturnSuccess;
}

IOReturn SurfaceITHC::hidSetFeature(const UInt8 *buf, UInt32 len) {
    setFeatCount++;
    IOLockLock(hwLock);
    bool ok = running && txSend(TX_CODE_SET_FEATURE, buf, len);
    IOLockUnlock(hwLock);
    DBG("set feature 0x%02x len %u -> %d", len ? buf[0] : 0, len, ok);
    return ok ? kIOReturnSuccess : kIOReturnIOError;
}

IOReturn SurfaceITHC::hidOutputReport(const UInt8 *buf, UInt32 len) {
    outCount++;
    IOLockLock(hwLock);
    bool ok = running && txSend(TX_CODE_OUTPUT_REPORT, buf, len);
    IOLockUnlock(hwLock);
    return ok ? kIOReturnSuccess : kIOReturnIOError;
}

// ---------------------------------------------------------------- IOService

bool SurfaceITHC::start(IOService *provider) {
    if (bootArg("-ithcoff")) return false;
    if (!super::start(provider)) return false;
    pci = OSDynamicCast(IOPCIDevice, provider);
    if (!pci) return false;
    verbose = bootArg("-ithcdbg");
    rawMode = bootArg("-ithcraw");
    usePolling = bootArg("-ithcpoll");
    LOG("starting (0x%04x), %s mode%s", pci->configRead16(kIOPCIConfigDeviceID), usePolling ? "polling" : "MSI",
        verbose ? ", verbose" : "");

    logLock = IOSimpleLockAlloc();
    hwLock = IOLockAlloc();
    featureLock = IOLockAlloc();
    if (!hwLock || !featureLock) return false;

    pci->setMemoryEnable(true);
    pci->setBusMasterEnable(true);
    powerOnTouchIC();
    mmioMap = pci->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    if (!mmioMap || mmioMap->getLength() < 0x1300) {
        LOG("cannot map BAR0");
        return false;
    }
    mmio = (volatile UInt8 *)mmioMap->getVirtualAddress();

    workLoop = IOWorkLoop::workLoop();
    if (!workLoop) return false;
    if (!usePolling) {
        int msiIndex = -1;
        for (int i = 0;; i++) {
            int type = 0;
            if (pci->getInterruptType(i, &type) != kIOReturnSuccess) break;
            if (type & kIOInterruptTypePCIMessaged) { msiIndex = i; break; }
        }
        if (msiIndex >= 0)
            irqSource = IOInterruptEventSource::interruptEventSource(
                this, OSMemberFunctionCast(IOInterruptEventAction, this, &SurfaceITHC::interruptOccurred), pci, msiIndex);
        if (!irqSource || workLoop->addEventSource(irqSource) != kIOReturnSuccess) {
            LOG("no MSI interrupt (index %d), falling back to polling", msiIndex);
            OSSafeReleaseNULL(irqSource);
            usePolling = true;
        }
    }
    pollMs = usePolling ? 100 : 250;
    pollTimer = IOTimerEventSource::timerEventSource(
        this, OSMemberFunctionCast(IOTimerEventSource::Action, this, &SurfaceITHC::pollTimerFired));
    if (!pollTimer || workLoop->addEventSource(pollTimer) != kIOReturnSuccess) return false;
    setProperty("InterruptMode", usePolling ? "polling" : "MSI");

    PMinit();
    pci->joinPMtree(this);
    registerPowerDriver(this, gPowerStates, 2);

    initCall = thread_call_allocate(&SurfaceITHC::initThunk, this);
    if (!initCall) return false;
    setProperty("Status", "initializing");
    registerService();
    thread_call_enter(initCall);   // init takes up to several seconds; keep it off the boot path
    return true;
}

void SurfaceITHC::stop(IOService *provider) {
    stopping = true;
    if (initCall) thread_call_cancel_wait(initCall);
    if (pollTimer) pollTimer->cancelTimeout();
    if (irqSource) irqSource->disable();
    if (hid) {
        hid->terminate(kIOServiceSynchronous);
        hid->release();
        hid = nullptr;
    }
    if (hwLock && mmio) {
        IOLockLock(hwLock);
        if (running) {
            setTouchEnabled(false);
            hwDisable();
            running = false;
        }
        wr64(RX(RX_ADDR), 0);
        wr64(R_DMA_TX_ADDR, 0);
        IOLockUnlock(hwLock);
    }
    if (workLoop) {
        if (pollTimer) workLoop->removeEventSource(pollTimer);
        if (irqSource) workLoop->removeEventSource(irqSource);
    }
    PMstop();
    super::stop(provider);
}

void SurfaceITHC::free() {
    if (initCall) { thread_call_free(initCall); initCall = nullptr; }
    OSSafeReleaseNULL(pollTimer);
    OSSafeReleaseNULL(irqSource);
    OSSafeReleaseNULL(workLoop);
    freeDMA();
    OSSafeReleaseNULL(repDesc);
    OSSafeReleaseNULL(mmioMap);
    if (hwLock) { IOLockFree(hwLock); hwLock = nullptr; }
    if (featureLock) { IOLockFree(featureLock); featureLock = nullptr; }
    if (logLock) { IOSimpleLockFree(logLock); logLock = nullptr; }
    super::free();
}

IOReturn SurfaceITHC::setPowerState(unsigned long state, IOService *) {
    if (!hwLock || !mmio) return kIOPMAckImplied;
    if (state == 0) {
        IOLockLock(hwLock);
        if (running) {
            LOG("going to sleep");
            setTouchEnabled(false);
            hwDisable();
            running = false;
        }
        IOLockUnlock(hwLock);
    } else if (!running && hid && !stopping && initCall) {
        LOG("waking up");
        thread_call_enter(initCall);
    }
    return kIOPMAckImplied;
}
