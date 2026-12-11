#include "SurfaceITHCHIDDevice.hpp"
#include "SurfaceITHC.hpp"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>

#define super IOHIDDevice
OSDefineMetaClassAndStructors(SurfaceITHCHIDDevice, IOHIDDevice)

bool SurfaceITHCHIDDevice::initWithOwner(SurfaceITHC *o) {
    if (!super::init()) return false;
    owner = o;
    return true;
}

IOReturn SurfaceITHCHIDDevice::newReportDescriptor(IOMemoryDescriptor **descriptor) const {
    // Default: an absolute pointer (like a tablet). macOS drives these natively; the touch IC's own
    // single-touch report 0x40 (tip + X/Y 0..32767) is translated into report 1 of this descriptor.
    static const UInt8 kPointerDesc[] = {
        0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x01, 0x09, 0x01, 0xA1, 0x00,
        0x05, 0x09, 0x19, 0x01, 0x29, 0x01, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02,
        0x95, 0x07, 0x81, 0x03,
        0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x00, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x02, 0x81, 0x02,
        0xC0, 0xC0,
    };
    if (owner && !owner->rawMode) {
        IOBufferMemoryDescriptor *p = IOBufferMemoryDescriptor::withBytes(kPointerDesc, sizeof(kPointerDesc), kIODirectionNone);
        if (!p) return kIOReturnNoMemory;
        *descriptor = p;
        return kIOReturnSuccess;
    }
    OSData *d = owner ? owner->reportDescriptor() : nullptr;
    if (!d) return kIOReturnNotReady;
    IOBufferMemoryDescriptor *b = IOBufferMemoryDescriptor::withBytes(d->getBytesNoCopy(), d->getLength(), kIODirectionNone);
    if (!b) return kIOReturnNoMemory;
    *descriptor = b;
    return kIOReturnSuccess;
}

OSString *SurfaceITHCHIDDevice::newTransportString() const { return OSString::withCString("SPI"); }
OSString *SurfaceITHCHIDDevice::newManufacturerString() const { return OSString::withCString("Microsoft"); }
OSString *SurfaceITHCHIDDevice::newProductString() const { return OSString::withCString("Surface Touch Screen (ITHC)"); }
OSNumber *SurfaceITHCHIDDevice::newVendorIDNumber() const { return OSNumber::withNumber(owner->vendorID, 32); }
OSNumber *SurfaceITHCHIDDevice::newProductIDNumber() const { return OSNumber::withNumber(owner->productID, 32); }
OSNumber *SurfaceITHCHIDDevice::newVersionNumber() const { return OSNumber::withNumber(owner->productRev, 32); }
OSNumber *SurfaceITHCHIDDevice::newLocationIDNumber() const { return OSNumber::withNumber(0x100006, 32); }

IOReturn SurfaceITHCHIDDevice::getReport(IOMemoryDescriptor *report, IOHIDReportType reportType, IOOptionBits options) {
    if (!report || reportType != kIOHIDReportTypeFeature) return kIOReturnUnsupported;
    UInt8 id = (UInt8)(options & 0xff);
    UInt32 cap = (UInt32)report->getLength();
    if (!cap || cap > 0x10000) return kIOReturnBadArgument;
    UInt8 *buf = (UInt8 *)IOMalloc(cap);
    if (!buf) return kIOReturnNoMemory;
    UInt32 len = cap;
    IOReturn r = owner->hidGetFeature(id, buf, &len);
    if (r == kIOReturnSuccess) report->writeBytes(0, buf, len);
    IOFree(buf, cap);
    return r;
}

IOReturn SurfaceITHCHIDDevice::setReport(IOMemoryDescriptor *report, IOHIDReportType reportType, IOOptionBits options) {
    if (!report) return kIOReturnBadArgument;
    UInt8 id = (UInt8)(options & 0xff);
    UInt32 len = (UInt32)report->getLength();
    if (len > 0x1000) return kIOReturnBadArgument;
    // The THC expects the report ID as the first byte (like Linux hidraw buffers).
    UInt8 *buf = (UInt8 *)IOMalloc(len + 1);
    if (!buf) return kIOReturnNoMemory;
    report->readBytes(0, buf + 1, len);
    UInt8 *p = buf + 1;
    if (id && (len == 0 || p[0] != id)) { p = buf; p[0] = id; len++; }
    IOReturn r;
    if (reportType == kIOHIDReportTypeFeature) r = owner->hidSetFeature(p, len);
    else if (reportType == kIOHIDReportTypeOutput) r = owner->hidOutputReport(p, len);
    else r = kIOReturnUnsupported;
    IOFree(buf, (UInt32)report->getLength() + 1);
    return r;
}
