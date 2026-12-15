#include "blueprint/sample.hpp"

namespace bp {

// Hand-written data. Entries marked "unverified" are not yet cross-checked
// against the datasheet.
Blueprint make_sample_blueprint() {
    Blueprint bp;

    bp.query = "STM32F103C8T6";

    // --- Identity -----------------------------------------------------------
    // STM32 F 103 C 8 T 6: C = 48 pins, 8 = 64 KB flash, T = LQFP, 6 = -40..+85 °C
    bp.identity.manufacturer = "STMicroelectronics";
    bp.identity.family       = "STM32F1 (mainstream, Cortex-M3)";
    bp.identity.part_number  = "STM32F103C8T6";
    bp.identity.type         = DeviceType::Mcu;
    bp.identity.flash        = "64 KB";
    bp.identity.package      = "LQFP48";
    bp.identity.temp_range   = "-40..+85 °C";

    // --- Sources ------------------------------------------------------------
    bp.sources.push_back(Source{
        .id = "s1",
        .url = "https://www.st.com/resource/en/datasheet/stm32f103c8.pdf",
        .page = std::nullopt, .retrieved_at = "2026-12-15"});
    bp.sources.push_back(Source{
        .id = "s2",
        .url = "https://www.st.com/resource/en/reference_manual/rm0008-stm32f101xx-stm32f102xx-stm32f103xx-stm32f105xx-and-stm32f107xx-advanced-armbased-32bit-mcus-stmicroelectronics.pdf",
        .page = std::nullopt, .retrieved_at = "2026-12-15"});
    bp.sources.push_back(Source{
        .id = "s3",
        .url = "https://www.st.com/resource/en/errata_sheet/es096-stm32f101x8b-stm32f102x8b-and-stm32f103x8b-medium-density-device-limitations-stmicroelectronics.pdf",
        .page = std::nullopt, .retrieved_at = "2026-12-15"});

    // --- Specs --------------------------------------------------------------
    bp.specs.push_back(Spec{.name = "Core", .value = "ARM Cortex-M3",
                            .unit = std::nullopt, .source_id = "s1"});
    bp.specs.push_back(Spec{.name = "Max CPU frequency", .value = "72",
                            .unit = "MHz", .source_id = "s1"});
    bp.specs.push_back(Spec{.name = "Flash", .value = "64",
                            .unit = "KB", .source_id = "s1"});
    bp.specs.push_back(Spec{.name = "SRAM", .value = "20",
                            .unit = "KB", .source_id = "s1"});
    bp.specs.push_back(Spec{.name = "GPIO count", .value = "37",
                            .unit = std::nullopt, .source_id = "s1"});

    // --- Power --------------------------------------------------------------
    bp.power = PowerInfo{
        .vdd_min_mv = 2000,
        .vdd_max_mv = 3600,
        .idd_max_ua = 50'000,
        .notes      = "IDD max in Run mode at 72 MHz, all peripherals enabled, "
                      "code from Flash. Depends on clock config and enabled "
                      "peripherals. (unverified)",
        .source_id  = "s1",
    };

    // --- Pinout (subset, LQFP48) --------------------------------------------
    // Pin numbers unverified against the datasheet pin definition table.
    bp.pinout = {
        Pin{.name = "PC13",  .number = 2,  .functions = {"PC13", "TAMPER-RTC"}, .source_id = "s1"},
        Pin{.name = "NRST",  .number = 7,  .functions = {"NRST"},                .source_id = "s1"},
        Pin{.name = "PB2",   .number = 20, .functions = {"PB2", "BOOT1"},        .source_id = "s1"},
        Pin{.name = "PA9",   .number = 30, .functions = {"PA9", "USART1_TX", "TIM1_CH2"}, .source_id = "s1"},
        Pin{.name = "PA10",  .number = 31, .functions = {"PA10", "USART1_RX", "TIM1_CH3"}, .source_id = "s1"},
        Pin{.name = "PA11",  .number = 32, .functions = {"PA11", "USBDM", "CAN_RX", "USART1_CTS", "TIM1_CH4"}, .source_id = "s1"},
        Pin{.name = "PA12",  .number = 33, .functions = {"PA12", "USBDP", "CAN_TX", "USART1_RTS", "TIM1_ETR"}, .source_id = "s1"},
        Pin{.name = "PA13",  .number = 34, .functions = {"JTMS-SWDIO", "PA13"},  .source_id = "s1"},
        Pin{.name = "PA14",  .number = 37, .functions = {"JTCK-SWCLK", "PA14"},  .source_id = "s1"},
        Pin{.name = "BOOT0", .number = 44, .functions = {"BOOT0"},               .source_id = "s1"},
    };

    // --- Interfaces ---------------------------------------------------------
    bp.interfaces = {"3x USART", "2x SPI", "2x I2C", "USB 2.0 Full-Speed",
                     "CAN 2.0B", "2x 12-bit ADC", "SWD / JTAG"};

    // --- Documents ----------------------------------------------------------
    bp.documents.push_back(Document{
        .kind = DocumentKind::Datasheet,
        .title = "DS5319: STM32F103x8/xB datasheet",
        .url = "https://www.st.com/resource/en/datasheet/stm32f103c8.pdf",
        .verified = false, .revision = std::nullopt});
    bp.documents.push_back(Document{
        .kind = DocumentKind::ReferenceManual,
        .title = "RM0008: STM32F101/102/103/105/107 reference manual",
        .url = "https://www.st.com/resource/en/reference_manual/rm0008-stm32f101xx-stm32f102xx-stm32f103xx-stm32f105xx-and-stm32f107xx-advanced-armbased-32bit-mcus-stmicroelectronics.pdf",
        .verified = false, .revision = std::nullopt});
    bp.documents.push_back(Document{
        .kind = DocumentKind::ProgrammingManual,
        .title = "PM0056: STM32F10xxx/20xxx/21xxx/L1xxxx Cortex-M3 programming manual",
        .url = "https://www.st.com/resource/en/programming_manual/pm0056-stm32f10xxx20xxx21xxxl1xxxx-cortexm3-programming-manual-stmicroelectronics.pdf",
        .verified = false, .revision = std::nullopt});
    bp.documents.push_back(Document{
        .kind = DocumentKind::Errata,
        .title = "ES096: STM32F101x8/B, F102x8/B, F103x8/B medium-density errata",
        .url = "https://www.st.com/resource/en/errata_sheet/es096-stm32f101x8b-stm32f102x8b-and-stm32f103x8b-medium-density-device-limitations-stmicroelectronics.pdf",
        .verified = false, .revision = std::nullopt});

    // --- Tooling ------------------------------------------------------------
    bp.tooling = Tooling{
        .ide         = {"STM32CubeIDE", "Keil MDK", "PlatformIO"},
        .sdk         = {"STM32CubeF1 (HAL/LL)", "CMSIS", "libopencm3"},
        .debug       = {"SWD", "JTAG"},
        .programmers = {"ST-LINK/V2", "SEGGER J-Link", "UART bootloader (system memory)"},
    };

    // --- Gotchas ------------------------------------------------------------
    bp.gotchas = {
        Gotcha{.text = "Boot mode is sampled from BOOT0/BOOT1(PB2) at reset: "
                       "BOOT0 = 0 boots from main Flash; BOOT0 = 1, BOOT1 = 0 "
                       "starts the built-in UART bootloader.",
               .source_id = "s2"},
        Gotcha{.text = "PA13/PA14 are SWDIO/SWCLK after reset. Remapping them "
                       "(AFIO_MAPR SWJ_CFG) or using them as GPIO locks out the "
                       "debugger; recover with 'connect under reset'.",
               .source_id = "s2"},
        Gotcha{.text = "PC13/PC14/PC15 sit in the backup domain: very low "
                       "current capability, low speed, not suitable to drive "
                       "LEDs directly at full current.",
               .source_id = "s1"},
        Gotcha{.text = "The I2C peripheral has several silicon limitations; "
                       "read the errata workarounds before using it.",
               .source_id = "s3"},
    };

    bp.confidence = Confidence::Low;

    return bp;
}

}  // namespace bp
