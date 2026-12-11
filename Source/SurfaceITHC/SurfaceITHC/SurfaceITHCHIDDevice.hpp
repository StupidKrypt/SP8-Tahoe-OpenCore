#pragma once
#include <IOKit/hid/IOHIDDevice.h>

class SurfaceITHC;

// HID device for the touch IC behind the THC. Its report descriptor comes from the device itself.
class SurfaceITHCHIDDevice : public IOHIDDevice {
    OSDeclareDefaultStructors(SurfaceITHCHIDDevice)

public:
    bool initWithOwner(SurfaceITHC *owner);
    IOReturn newReportDescriptor(IOMemoryDescriptor **descriptor) const override;
    OSString *newTransportString() const override;
    OSString *newManufacturerString() const override;
    OSString *newProductString() const override;
    OSNumber *newVendorIDNumber() const override;
    OSNumber *newProductIDNumber() const override;
    OSNumber *newVersionNumber() const override;
    OSNumber *newLocationIDNumber() const override;
    IOReturn getReport(IOMemoryDescriptor *report, IOHIDReportType reportType, IOOptionBits options) override;
    IOReturn setReport(IOMemoryDescriptor *report, IOHIDReportType reportType, IOOptionBits options) override;

private:
    SurfaceITHC *owner {nullptr};
};
