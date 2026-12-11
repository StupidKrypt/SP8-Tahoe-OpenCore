# SurfaceITHC

macOS kext for the Intel Touch Host Controller (touchscreen/pen on Surface Pro 7+/8, Laptop 4, Laptop Studio).
Port of the legacy-mode path of [quo/ithc-linux](https://github.com/quo/ithc-linux) (CC0).
Publishes the touch IC as an IOHIDDevice using the device's own report descriptor.

Boot args: `-ithcoff` (disable), `-ithcpoll` (poll instead of MSI), `-ithcdbg` (verbose log), `-ithcraw` (publish the raw touch IC descriptor instead of the absolute-pointer translation).
Experimental.
