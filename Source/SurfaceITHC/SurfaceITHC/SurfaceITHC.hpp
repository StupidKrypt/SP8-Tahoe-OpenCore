// SurfaceITHC - Intel Touch Host Controller driver for macOS (Surface Pro 7+/8, Laptop 4, ...).
// Port of the legacy-mode path of quo/ithc-linux. Publishes the touch IC as an IOHIDDevice.
#pragma once

#include <IOKit/IOService.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOInterruptEventSource.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOLocks.h>
#include <kern/thread_call.h>

#define ITHC_NUM_RX_BUF 16
#define ITHC_RX_CHANNEL 1
#define ITHC_PAGE 4096

struct ITHCDMABuffer {
    IOBufferMemoryDescriptor *md {nullptr};
    IODMACommand *dma {nullptr};
    UInt8 *vaddr {nullptr};
    UInt64 iova {0};
    UInt32 size {0};
};

class SurfaceITHCHIDDevice;

class SurfaceITHC : public IOService {
    OSDeclareDefaultStructors(SurfaceITHC)

public:
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    void free() override;
    IOReturn setPowerState(unsigned long state, IOService *dev) override;

    // used by SurfaceITHCHIDDevice
    IOReturn hidGetFeature(UInt8 reportID, UInt8 *buf, UInt32 *len);
    IOReturn hidSetFeature(const UInt8 *buf, UInt32 len);
    IOReturn hidOutputReport(const UInt8 *buf, UInt32 len);
    OSData *reportDescriptor() const { return repDesc; }
    UInt16 vendorID {0}, productID {0};
    UInt32 productRev {0};
    bool rawMode {false};   // -ithcraw: publish the touch IC descriptor as-is instead of an absolute pointer

private:
    IOPCIDevice *pci {nullptr};
    IOMemoryMap *mmioMap {nullptr};
    volatile UInt8 *mmio {nullptr};
    IOWorkLoop *workLoop {nullptr};
    IOInterruptEventSource *irqSource {nullptr};
    IOTimerEventSource *pollTimer {nullptr};
    IOLock *hwLock {nullptr};
    IOLock *featureLock {nullptr};
    thread_call_t initCall {nullptr};
    SurfaceITHCHIDDevice *hid {nullptr};
    OSData *repDesc {nullptr};

    bool usePolling {false};
    bool verbose {false};
    volatile bool running {false};
    volatile bool resetPending {false};
    volatile bool stopping {false};
    UInt32 pollMs {100};

    // device info
    UInt32 maxRx {0}, maxTx {0}, touchCfg {0};
    // DMA
    UInt32 rxPages {0}, txPages {0};
    ITHCDMABuffer rxPrds, txPrds, txBuf;
    ITHCDMABuffer rxBufs[ITHC_NUM_RX_BUF];
    UInt32 numReceived {0};
    bool dmaAllocated {false};
    // get-feature handshake (protected by hwLock)
    UInt8 *featBuf {nullptr};
    UInt32 featLen {0};
    volatile bool featDone {false};
    // stats
    UInt32 inputCount {0}, errorCount {0}, badCount {0};

    // MMIO
    inline UInt32 rd32(UInt32 o) { return *(volatile UInt32 *)(mmio + o); }
    inline UInt16 rd16(UInt32 o) { return *(volatile UInt16 *)(mmio + o); }
    inline UInt8 rd8(UInt32 o) { return *(volatile UInt8 *)(mmio + o); }
    inline void wr32(UInt32 o, UInt32 v) { *(volatile UInt32 *)(mmio + o) = v; }
    inline void wr16(UInt32 o, UInt16 v) { *(volatile UInt16 *)(mmio + o) = v; }
    inline void wr8(UInt32 o, UInt8 v) { *(volatile UInt8 *)(mmio + o) = v; }
    inline void wr64(UInt32 o, UInt64 v) { wr32(o, (UInt32)v); wr32(o + 4, (UInt32)(v >> 32)); }
    void bits32(UInt32 o, UInt32 mask, UInt32 val) { wr32(o, (rd32(o) & ~mask) | (val & mask)); }
    void bits8(UInt32 o, UInt8 mask, UInt8 val) { wr8(o, (UInt8)((rd8(o) & ~mask) | (val & mask))); }
    bool wait32(UInt32 o, UInt32 mask, UInt32 val, const char *what);
    bool wait8(UInt32 o, UInt8 mask, UInt8 val, const char *what);
    void logRegs(const char *where);
    void logf(const char *fmt, ...) __attribute__((format(printf, 2, 3)));
    void hexdump(const char *tag, const UInt8 *p, UInt32 len, UInt32 max);
    void publishDebug();
    char logBuf[6144] {};
    UInt32 logLen {0};
    volatile bool logDirty {false};
    IOSimpleLock *logLock {nullptr};
    UInt32 irqCount {0}, setFeatCount {0}, getFeatCount {0}, outCount {0};

    // hardware
    void powerOnTouchIC();
    void disableInterrupts();
    void clearInterrupts();
    void hwDisable();
    void setLTR(UInt64 activeNs, UInt64 idleNs);
    bool setSpiConfig(UInt8 clkdiv, bool clkdiv8, UInt8 readMode, UInt8 writeMode);
    bool spiCommand(UInt8 cmd, UInt32 offset, UInt32 size, void *data);
    bool setTouchEnabled(bool enable);
    bool legacyInit();
    bool hwInit();
    bool hwStartLocked();

    // DMA
    bool allocBuffer(ITHCDMABuffer &b, UInt32 size);
    void freeBuffer(ITHCDMABuffer &b);
    bool allocDMA();
    void freeDMA();
    void rxPut(UInt32 idx);
    UInt32 rxGet(UInt32 idx);
    void rxInitRegs();
    void txInitRegs();
    bool txSend(UInt32 code, const void *data, UInt32 size);

    // data path
    void processRx();
    void serviceDevice();
    bool fetchReportDescriptor();
    void interruptOccurred(IOInterruptEventSource *src, int count);
    void pollTimerFired(IOTimerEventSource *src);
    static void initThunk(thread_call_param_t p0, thread_call_param_t p1);
    void initThread();
    void updateStats();
};
