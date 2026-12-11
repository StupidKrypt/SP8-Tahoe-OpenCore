// Intel Touch Host Controller register map (legacy / IPTS-over-SPI mode).
// Offsets and bit meanings come from quo/ithc-linux (public domain / CC0), src/ithc-regs.h.
#pragma once

#define BIT(n) (1u << (n))

// --- register offsets (BAR0) ---
#define R_LTR_CONFIG            0x0014
#define R_CONTROL               0x1008
#define R_SPI_CONFIG            0x1010
#define R_ERROR_CONTROL         0x1020
#define R_ERROR_STATUS          0x1024
#define R_ERROR_FLAGS           0x1028
#define R_SPI_CMD_CONTROL       0x1040  // u8
#define R_SPI_CMD_CODE          0x1041  // u8
#define R_SPI_CMD_SIZE          0x1042  // u16
#define R_SPI_CMD_STATUS        0x1044
#define R_SPI_CMD_OFFSET        0x1048
#define R_SPI_CMD_DATA          0x104c  // 16 x u32
#define R_DMA_TX_ADDR           0x1090  // u64, write lo then hi
#define R_DMA_TX_CONTROL        0x1098  // u8
#define R_DMA_TX_NUM_PRDS       0x109b  // u8
#define R_DMA_TX_STATUS         0x109c
#define R_IRQ_CAUSE             0x10bc
#define R_DMA_RX(ch)            (0x1100 + (ch) * 0x100)
#define RX_ADDR                 0x00    // u64
#define RX_NUM_BUFS             0x08    // u8
#define RX_NUM_PRDS             0x09    // u8
#define RX_CONTROL              0x0c    // u8
#define RX_HEAD                 0x0d    // u8
#define RX_TAIL                 0x0e    // u8
#define RX_CONTROL2             0x0f    // u8
#define RX_STATUS               0x10
#define RX_INIT_UNKNOWN         0x28

// --- bits ---
#define LTR_CONFIG_ENABLE_ACTIVE            BIT(0)
#define LTR_CONFIG_TOGGLE                   BIT(1)
#define LTR_CONFIG_ENABLE_IDLE              BIT(2)
#define LTR_CONFIG_APPLY                    BIT(3)
#define LTR_CONFIG_IDLE_LTR_SCALE(x)        (((x) & 7) << 4)
#define LTR_CONFIG_IDLE_LTR_VALUE(x)        (((x) & 0x3ff) << 7)
#define LTR_CONFIG_ACTIVE_LTR_SCALE(x)      (((x) & 7) << 17)
#define LTR_CONFIG_ACTIVE_LTR_VALUE(x)      (((x) & 0x3ff) << 20)
#define LTR_CONFIG_STATUS_ACTIVE            BIT(30)
#define LTR_CONFIG_STATUS_IDLE              BIT(31)

#define CONTROL_QUIESCE                     BIT(1)
#define CONTROL_IS_QUIESCED                 BIT(2)
#define CONTROL_NRESET                      BIT(3)
#define CONTROL_READY                       BIT(29)

#define SPI_CONFIG_READ_MODE(x)             (((x) & 3) << 2)
#define SPI_CONFIG_READ_CLKDIV(x)           (((x) & 7) << 4)
#define SPI_CONFIG_WRITE_MODE(x)            (((x) & 3) << 18)
#define SPI_CONFIG_WRITE_CLKDIV(x)          (((x) & 7) << 20)
#define SPI_CONFIG_CLKDIV_8                 BIT(23)
#define SPI_MODE_SINGLE                     0
#define SPI_MODE_DUAL                       1
#define SPI_MODE_QUAD                       2

#define ERROR_STATUS_DMA                    BIT(28)
#define ERROR_STATUS_SPI                    BIT(30)
#define ERROR_FLAG_DMA_RX_TIMEOUT           BIT(12)

#define SPI_CMD_CONTROL_SEND                BIT(0)
#define SPI_CMD_CONTROL_IRQ                 BIT(1)
#define SPI_CMD_CODE_READ                   4
#define SPI_CMD_CODE_WRITE                  6
#define SPI_CMD_STATUS_DONE                 BIT(0)
#define SPI_CMD_STATUS_ERROR                BIT(1)
#define SPI_CMD_STATUS_BUSY                 BIT(3)

#define DMA_TX_CONTROL_SEND                 BIT(0)
#define DMA_TX_CONTROL_IRQ                  BIT(3)
#define DMA_TX_STATUS_DONE                  BIT(0)
#define DMA_TX_STATUS_ERROR                 BIT(1)
#define DMA_TX_STATUS_UNKNOWN_2             BIT(2)

#define DMA_RX_CONTROL_ENABLE               BIT(0)
#define DMA_RX_CONTROL_IRQ_UNKNOWN_1        BIT(1)
#define DMA_RX_CONTROL_IRQ_ERROR            BIT(3)
#define DMA_RX_CONTROL_IRQ_READY            BIT(4)
#define DMA_RX_CONTROL_IRQ_DATA             BIT(5)
#define DMA_RX_CONTROL2_RESET               BIT(7)
#define DMA_RX_WRAP_FLAG                    BIT(7)
#define DMA_RX_STATUS_ERROR                 BIT(3)
#define DMA_RX_STATUS_READY                 BIT(4)
#define DMA_RX_STATUS_HAVE_DATA             BIT(5)
#define DMA_RX_STATUS_ENABLED               BIT(8)

#define INIT_UNKNOWN_31                     BIT(31)

// --- PRDs ---
#define PRD_SIZE_MASK            0xffffff
#define PRD_FLAG_END             0x1000000

struct ITHCPRD {
    UInt64 addr;   // physical address / 1024
    UInt32 size;   // bytes (| PRD_FLAG_END on last)
    UInt32 unused;
} __attribute__((packed));

// --- touch IC config block, read over SPI at offset 0 (legacy mode) ---
#define DEVCFG_DMA_RX_SIZE(x)          ((((x) & 0x3fff) + 1) << 6)
#define DEVCFG_DMA_TX_SIZE(x)          (((((x) >> 14) & 0x3ff) + 1) << 6)
#define DEVCFG_TOUCH_MASK              0x3f
#define DEVCFG_TOUCH_ENABLE            BIT(0)
#define DEVCFG_TOUCH_HID_REPORT_ENABLE BIT(2)
#define DEVCFG_TOUCH_POWER_STATE(x)    (((x) & 7) << 3)
#define DEVCFG_DEVICE_ID_TIC           0x43495424 // "$TIC"
#define DEVCFG_SPI_CLKDIV(x)           (((x) >> 1) & 7)
#define DEVCFG_SPI_CLKDIV_8            BIT(4)
#define DEVCFG_SPI_SUPPORTS_DUAL       BIT(6)
#define DEVCFG_SPI_SUPPORTS_QUAD       BIT(7)

struct ITHCDeviceConfig {
    UInt32 irq_cause;       // 00
    UInt32 error;           // 04
    UInt32 dma_buf_sizes;   // 08
    UInt32 touch_cfg;       // 0c
    UInt32 touch_state;     // 10
    UInt32 device_id;       // 14  "$TIC"
    UInt32 spi_config;      // 18
    UInt16 vendor_id;       // 1c
    UInt16 product_id;      // 1e
    UInt32 revision;        // 20
    UInt32 fw_version;      // 24
    UInt32 command;         // 28
    UInt32 fw_mode;         // 2c
    UInt32 _unknown_30;     // 30
    UInt8  eds_minor_ver;   // 34
    UInt8  eds_major_ver;   // 35
    UInt8  interface_rev;   // 36
    UInt8  eu_kernel_ver;   // 37
    UInt32 _unknown_38;     // 38
    UInt32 _unknown_3c;     // 3c
} __attribute__((packed));
static_assert(sizeof(ITHCDeviceConfig) == 64, "config size");

// RX/TX message codes (legacy mode)
#define RX_CODE_INPUT_REPORT          3
#define RX_CODE_FEATURE_REPORT        4
#define RX_CODE_REPORT_DESCRIPTOR     5
#define RX_CODE_RESET                 7
#define TX_CODE_SET_FEATURE           3
#define TX_CODE_GET_FEATURE           4
#define TX_CODE_OUTPUT_REPORT         5
#define TX_CODE_GET_REPORT_DESCRIPTOR 7

#define RX_HEADER_SIZE 64  // u32 code, u32 data_size, u32 unknown[14]
