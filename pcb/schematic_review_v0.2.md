# Schematic Review: USB-LiDAR-VL53L9 v0.2

- **Date:** 2026-12-13
- **Scope:** all 5 schematic sheets (root, Microcontroller & USB, Power, LiDAR Sensor, IMU Sensor), including uncommitted changes to `power.kicad_sch`
- **Branch:** `dev-v0.2`

## How it was checked

- ERC run with `kicad-cli` (KiCad 10.0.6)
- Netlist compared with the v0.1 schematic (`pcb/v0.1/`), which was assembled and works
- Every MCU pin checked against the firmware pin configuration (`firmware/USB-LiDAR-VL53L9-STM32C552KEU6.ioc2` and `generated/hal/`)
- Power, decoupling and I/O checked against the VL53L9 datasheet (`doc/DS_vl53l9cx.pdf`, DS14879 Rev 9)
- Datasheets read for every new LCSC part
- Schematic and PCB compared with a DRC parity check: 0 footprint errors

**Summary:** 2 blockers (the MCU can't be programmed, and the buck converter's pinout is unconfirmed), 2 major issues, 9 minor ones. Item 4 was downgraded from major to minor after a deeper analysis, and keeps its number.

---

## 🔴 Blockers

### 1. No way to program the MCU

There is no SWD connector or test pad anywhere, in the schematic or on the PCB.

- v0.1's J3 connector (3V3, SWDIO, SWDCLK, SWO, NRST, GND) was removed.
- The 100 nF capacitor on NRST (C21) was removed too.
- `SWDIO`, `SWDCLK`, `SWO` and `~{RESET}` are labels connected to nothing. These are the 4 ERC `isolated_pin_label` warnings.
- The firmware still configures PA13, PA14 and PB3 for SWD, and the sheet subtitle still says "debug ports".
- BOOT0 only has a pull-down (R8), so the system bootloader can't be entered either.

**Fix:**
- Add a Tag-Connect TC2030-NL footprint (no BOM cost) or bare SWD pads: 3V3, SWDIO, SWCLK, NRST, GND, and optionally SWO.
- Add back 100 nF from NRST to GND.
- Add a BOOT0 emergency pad (see below).

**Plan: flashing and updates over USB DFU**

Production flashing and user updates go over USB, through the ROM bootloader. SWD then becomes the port for debugging and last-resort recovery, for example after bad option bytes.

What AN2606 Rev 71 §11 (STM32C55xxx/562xx) says about the ROM bootloader:
- **USB DFU on PA11/PA12**, the board's existing USB pins.
- **No crystal needed.** It runs from the internal oscillator: HSI 144 MHz / 3 = 48 MHz, with CRS clock recovery from USB. The HSE crystal is only used by the FDCAN bootloader and only at 12/24/48 MHz, so the 16 MHz crystal is simply ignored.
- **Bootloader entry (Pattern 19):**
  - BOOT0 option bit = 1 with BOOT_SEL = 0, or
  - BOOT0 option bit = 0, BOOT_SEL = 0 and user flash empty, or
  - BOOT_SEL = 1 and BOOT0 pin = 1.
- **Software entry:** setting `FLASH_ACR_EMPTY` (bit 16, present in `stm32c552xx.h`) and then resetting forces the bootloader, according to ST's C5 boot-selection article. This needs BOOT_SEL = 0. With BOOT_SEL = 1, a direct jump to the bootloader is needed instead (AN2606 Figure 19 shows "JumpToBL"); test this.

**Production flashing:** one `STM32_Programmer_CLI` script per board (STM32CubeProgrammer v2.22 or later supports C5):
- write the firmware: `-c port=usb1 -w fw.bin 0x08000000 -v`
- set the option bytes:
  - **BL_COM_CFG = USB only.** By default the bootloader also listens on interfaces that this board already uses for other signals:
    - UART4 on PA0/PA1, which is the J2 UART
    - USART2 on PA2/PA3: TRIGGER_IN and LIDAR_SYNC
    - FDCAN1 on PB5/PB6: TRIGGER_OUT
    - SPI1 on PA4–PA7: the IMU bus
    - SPI3 on PB0/PB1/PB8: IMU interrupts and the LED

    Activity on any of these could make the bootloader lock onto the wrong interface.
  - BOOT_SEL and the BOOT0 option bit, according to the strategy chosen below
- reset with `-rst`.

Still to check: whether new chips ship with BOOT_SEL = 0 or 1, which decides whether they enter DFU automatically when the flash is empty.

**User updates:**
- In firmware, add a CDC command (for example `B`) that reboots into the bootloader.
- Optionally, add a TinyUSB DFU runtime interface (`CFG_TUD_DFU_RUNTIME`) so `dfu-util` can switch the device into DFU mode on its own.
- In the web app, add an "Update firmware" button:
  1. Send `B` over Web Serial.
  2. Connect over WebUSB to 0483:df11.
  3. Flash the image with a DfuSe-capable WebDFU library.
- Windows needs a one-time WinUSB driver install (Zadig, or the driver that ships with STM32CubeProgrammer), because the ROM bootloader has no Microsoft OS descriptors.

**BOOT0 emergency pad**
- Add a 2-pad solder jumper (`Jumper:SolderJumper_2_Open`, excluded from the BOM) between the BOOT0 net and +3V3, next to R8.
- To use it: short the pads, plug in USB, then release. Shorting draws 0.33 mA through R8.
- Keep +5V and other nets away from the pads. Leave the pads uncovered by solder mask, and label the silkscreen "BOOT".
- It only works when **BOOT_SEL = 1**, because with BOOT_SEL = 0 the pin is ignored. Choose the option-byte strategy accordingly:
  - **Preferred:** BOOT_SEL = 1, with the pad for emergencies and a direct jump to the bootloader for normal updates. Use this if the jump works.
  - **Fallback:** BOOT_SEL = 0 with the `FLASH_ACR_EMPTY` reboot. In that case the pad only helps new parts that ship with BOOT_SEL = 1.

### 2. U5 (SGM6013-3.3) pinout is unverified, and v0.1 never tested it

The v0.1 production BOM (`pcb/production/v0.1/`) shows the board was built with the **TI LM3670MF-3.3**. The SGM6013 was only swapped into the v0.1 schematic afterwards, so this part has never been on a working board.

The SGM6013 datasheet (REV A.1, page 3) contradicts itself on the TSOT-23-5 pinout:

| Source | Pin 1 | Pin 2 | Pin 3 | Pin 4 | Pin 5 |
|---|---|---|---|---|---|
| Pin description table (= schematic = LM3670) | VIN | GND | EN | FB | SW |
| Pin configuration drawing | **RUN** | GND | **SW** | **VIN** | **VFB/VOUT** |

- For the other package (TDFN-2×2-6L), the table and drawing agree.
- The drawing matches the common pinout for this kind of 1.6 MHz buck (LTC3406, RT8008, AP3406 style).
- If the drawing is right, the current layout puts 5 V on the enable and switch pins.

**Fix:** before ordering, confirm the pinout using one of these:
- the EasyEDA/LCSC symbol and footprint for C2908141
- SGMICRO support
- a real part, measured with a meter's diode mode

---

## 🟠 Major

### 3. D1 (BAT54C) is undersized

The diode that combines USB power and the expansion-connector 5 V into one supply is too small for the board's current.

JSMSEMI BAT54C ratings:
- IF = 200 mA
- PD = 250 mW
- Vf = 0.8 V max at 100 mA (not specified at 200 mA)

**Typical load:** about 255 mA on 3.3 V.
- VL53L9 while ranging: 20 + 50 + 5 + 110 + 20 mA across its five supplies
- plus the MCU, IMU and LEDs

At the buck's efficiency and ~4.4 V after the diode, that is about **220 mA through D1 in normal operation**, already over its rating, and about 0.2 W of dissipation.

**Worst case:** the VL53L9 datasheet maximum is about 670 mA on 3.3 V, and peaks can be 50% higher. That is about 600 mA on the 5 V side.

**Fix (decided): two discrete B5819WS diodes (SOD-323), one per input.**

```
J1 VBUS (+5V_USB) ──┬── D_USB (B5819WS) ──┐
                    D4 ESD                 │ +5V_OR
                    ┴                      ├── FB1 ──┬── 100nF ──┬── 10µF 0805 16V ── U5 VIN/EN   (+5V)
J2 pin1 (+5V_EXT) ──┬── D_EXT (B5819WS) ──┘          ┴           ┴
                    D6 ESD
                    ┴
```

- **Net names:** the cathode node is `+5V_OR`. After FB1 the net stays `+5V`.
- **FB1:** keep it. One bead after the diodes covers both inputs:
  - it keeps the buck converter's switching noise off the USB cable and the J2 harness
  - it damps ringing when a cable is plugged in
  - it is rated 1 A, with about 45 mV drop at 220 mA
- **Capacitors:** use one 10 µF 0805 16 V plus 100 nF at the buck input, which also fixes item 7. None are needed before the diodes. Optionally, add a 100 nF footprint near J2 pin 1, left unfitted.
- **ESD diodes:** keep D4 and D6 at the connectors, before the Schottky diodes. A Schottky passes positive ESD straight through to the buck input. Use the 5.5 V version (item 6).
- **Side effects:**
  - D_EXT blocks a reversed supply on J2.
  - D_USB stops +5V_EXT from backfeeding the USB VBUS pin.
  - Worst-case headroom is 4.4 V − 0.4 V − 0.05 V ≈ 3.95 V at the buck input. That is fine because the SGM6013 runs at 100% duty cycle.
  - Each diode dissipates about 90 mW typically and about 0.3 W at the 600 mA worst case, so give the cathodes some copper.
- **Check** the forward voltage and power dissipation in the datasheet of the actual LCSC B5819WS part; they vary by manufacturer.
- **Measure on v0.2:** hot-plug overshoot at the buck input, for both USB and J2. The SGM6013's absolute maximum is 6 V.

### 4. 🟡 I3C pull-ups R1/R3 changed from 2k2 (worked on v0.1) to 1k (downgraded to minor)

A closer analysis showed that the 1.8 V-side pull-ups (R_A = R1/R3) barely matter in this circuit. The 3.3 V-side 1k pull-ups (R_B = R5/R6), which didn't change, dominate almost everything.

**How the LSF0102 splits the work**

The LSF0102 is one pass transistor per line. Its gate is biased at about VREF_A plus the transistor threshold, so it conducts until the 1.8 V side reaches about 1.8 V, then switches off.

| Bus phase | What sets the behaviour | Does R_A matter? |
|---|---|---|
| Anyone drives **low** | The driver sinks 1.8/R_A **plus 3.3/R_B**, both through the transistor | **Yes**, it adds current |
| MCU drives **high**, push-pull (all of SCL, and controller writes on SDA) | The transistor charges the 1.8 V side quickly, past the VL53L9's 1.26 V input-high threshold | Only the last ~0.2 V |
| VL53L9 drives **high**, push-pull (I3C reads) | The VL53L9 charges the 3.3 V side to ~1.8 V through the transistor, then **R_B alone** takes it to 3.3 V | **No** |
| Open-drain release (DAA, address header, ACK) | Phase 1: R_A and R_B together charge both sides. Phase 2: R_B alone finishes the 3.3 V side | Phase 1 only |

**1. Sink current: the only real cost**

| | From 1.8 V side | From 3.3 V side | Total |
|---|---|---|---|
| v0.1 (2k2 / 1k) | 0.82 mA | 3.3 mA | **4.1 mA** |
| v0.2 (1k / 1k) | 1.8 mA | 3.3 mA | **5.1 mA** (+24%) |

- The MCU sees a low level of: VL53L9 output-low voltage + I × R_on of the LSF0102 (a few Ω).
- The extra 1 mA raises it by 1 mA × the VL53L9 driver's output resistance. For a typical 25–60 Ω driver that is **+25–60 mV**.
- The STM32 input-low threshold is about 1.0 V (typically 0.3 × VDD; check the C552 datasheet), so normally there is plenty of margin.
- It only becomes critical if the VL53L9 driver is weak, around 200 Ω or more. Then 5.1 mA × 200 Ω ≈ 1.0 V reaches the threshold, where v0.1's 4.1 mA gave 0.82 V.
- ST only specifies the output-low voltage at 0.1 mA (0.2 × IOVDD), so a weak driver can't be ruled out on paper. However, the part supports I²C at 1 Mbps (Fast-mode Plus class), which implies a strong driver. v0.1 already ran at 4.1 mA without problems.
- When the MCU drives low it sinks 5.1 mA, well within an STM32 pin's ~8 mA rating at 0.4 V.

**2. Rise time.** Slightly better with 1k, but irrelevant. The open-drain phase-1 time constant drops from 688 Ω (2k2 ‖ 1k) to 500 Ω, about 27% faster. Push-pull edges at 12.5 MHz don't depend on R_A.

**3. Power.** About +0.8 mW while streaming (1.8²/1k versus 1.8²/2k2, low about 50% of the time). Negligible.

**4. LSF0102 limits.** TI's guidance is to keep the current through the transistor below about 15 mA. 5.1 mA is well within that.

**Don't change R5/R6.** Raising them to 2k2 would cut the sink current more, but would slow the 3.3 V side's climb from 1.8 V to 3.3 V during reads. That climb would take about 14 ns of a 40 ns half-period at 12.5 MHz, which is tight. R_B = 1k is the right value.

**Conclusion**
- **Risk:** low. The change is a 24% increase in an unspecified sink current, and most of that current (3.3 mA) comes from the unchanged R5/R6.
- **Benefit:** a marginally faster open-drain phase, and one fewer BOM line, since all four pull-ups are now 1k.

**Fix:** keep 1k, and verify it on v0.2 (it only means swapping two 0402 resistors):
1. Probe SDA on the **3.3 V side** (U2 pin 6) during an I3C read at 12 MHz.
2. Look at the low level during bits the VL53L9 drives (read data and ACKs).
3. Below about 0.4 V, 1k is fine with plenty of margin. Above about 0.6 V, go back to 2k2.

### 5. LiDAR decoupling has lower effective capacitance than v0.1

| Rail | Part | Effective under DC bias (approx.) |
|---|---|---|
| AVDD (C4), DVDD (C5) | 4.7 µF **0402 6.3 V** (v0.1 used 0603) | about 2 µF at 2.8 V |
| VBAT_LDD (C1), VBAT_RX (C2) | 10 µF 0603 10 V | about 5–6 µF at 3.3 V |

- The capacitor values match ST's reference schematic (10 / 10 / 1 / 4.7 / 4.7 µF).
- The smaller 0402 sizes lose more capacitance under DC voltage.
- The VBAT rails see peaks of about 375 mA.

**Fix:**
- Go back to 0603 for C4 and C5.
- Consider 22 µF, or 0805 parts, for C1 and C2.

---

## 🟡 Minor

### 6. VBUS protection diode rating is marginal

- PESD5V0S1UL (D4, D6) has a working voltage of only 5.0 V.
- USB VBUS can sit at 5.25–5.5 V.
- v0.1's DF2B7AE was rated 5.5 V.
- **Fix:** **PESD5V0S1ULS** has the same footprint, a 5.5 V working voltage and otherwise similar specs.

### 7. 5 V capacitance is above the USB limit

- C13 + C15 + C23 = 20.1 µF nominal, against the USB 2.0 limit of 10 µF at attach. v0.1 had about 9.5 µF.
- After DC-bias derating it is about 10 µF effective, which is borderline for inrush current.
- **Fix:** use one 10 µF 0805 16 V plus 100 nF, which keeps about 6–7 µF effective at 5 V. That meets the SGM6013's ≥ 4.7 µF requirement and stays under the 10 µF limit. See item 3.

### 8. +5V_EXT has no protection

- There is no overvoltage protection on J2 pin 1, and the SGM6013's absolute maximum is 6 V.
- With the item 3 fix, D_EXT blocks a reversed supply.
  - D6 still sits before D_EXT, so a reversed supply drives D6 forward and shorts the supply, probably destroying the small SOD-882 part.
  - The board itself survives.
- **Fix:** at minimum, state the input voltage limit and the polarity warning in the README pin table.

### 9. LIDAR_SYNC is a 3.3 V output wired to a 1.8 V input

- PA3 (3.3 V) connects directly to the VL53L9 SYNC_IN pin, whose absolute maximum is 1.98 V.
- This is safe only because the firmware configures PA3 as open-drain (`mx_gpio_default.c`), with R20 pulling up to 1.8 V.
- If a later CubeMX regeneration sets PA3 to push-pull, the sensor gets overdriven.
- **Fix:** add a note on the schematic, or route the signal through a level shifter.

### 10. DVDD LDO (U7) heat

- Worst case: (3.3 V − 1.2 V) × 120 mA ≈ 0.25 W in SOT-23-5, a rise of roughly 50–60 °C.
- The datasheet warns that heat near the sensor raises ranging noise.
- **Fix:** keep U7 away from U1 in the layout.

### 11. LIDAR_CLK series resistor

- R21 is now 0R; v0.1 used 22R.
- Keep the footprint, and fit 22R if you see ringing on the 16 MHz AP_CLK.
- The VL53L9 allows at most 200 ps of clock jitter.

### 12. ERC power flags

- The 6 `power_pin_not_driven` errors come from missing PWR_FLAGs on +5V_USB, +5V_EXT, +5V, +3V3 and +1V8.
- **Fix:** add the flags so real errors stand out.

### 13. Housekeeping

- D2's MPN has leading spaces (`"  XL-1608SURC-06"`), which will break BOM matching.
- The title block date is still 2026-06-06.
- U7 is listed as RICHTEK while U8 and U9 are TECH PUBLIC.
  - This is fine electrically.
  - The TECH PUBLIC parts only have weaker dropout above 200 mA, well above what this board draws.

---

## 💡 BOM-cost opportunity

The VL53L9 datasheet allows **AVDD = 3.3 V**, shared with the VBAT supply.

- This would remove U9 (the 2.8 V LDO) and C21/C22.
- It needs a driver setting.
- AVDD at 3.3 V must stay within **3.13–3.45 V**, which is −5.2% / +4.5%, not a symmetric ±5%.

**Budget with the SGM6013 on the 3.3 V rail:**

| Contribution | Low side | High side |
|---|---|---|
| DC accuracy, SGM6013-3.3 (3.188–3.412 V) | −112 mV | +112 mV |
| Load regulation (0.5% typ) | −16 mV | — |
| Line regulation (0.6 %/V max × ~0.6 V input variation) | −12 mV | +12 mV |
| Switching ripple (half of p-p, worst case) | −5 mV | +5 mV |
| **Subtotal** | **3.15 V** | **3.43 V** |
| **Margin left for load transients** | **~15 mV** | **~20 mV** |

- **Switching ripple is small.** ΔI = V_out·(1 − V_out/V_in)/(L·f) = 0.32 A typical and 0.49 A worst case (5 V input, 1.76 µH, 1.3 MHz). Assuming only C16 at about 6 µF effective, that gives about 6–10 mV p-p.
- **Below about 40 mA the buck switches to burst mode,** where ripple is tens of mV. This only applies in standby.
- **Laser pulses eat the remaining margin.** VBAT_LDD load steps of 250–375 mA on the same rail probably cause dips of tens of mV, more than the ~15 mV left.
- **Adding output capacitance barely helps:**
  - It doesn't change the ±112 mV accuracy, which is the dominant term.
  - With internal current-mode compensation, more capacitance mostly lowers the loop bandwidth, so the dip on a load step stays about the same.
  - The SGM6013 is only characterized with 10 µF on its output.
- **What does help:**
  - Bulk capacitance at the VBAT pins (item 5).
  - A ferrite plus about 4.7 µF on the AVDD branch, to keep the VBAT pulses off AVDD.
  - A tighter-accuracy buck (±1.5–2%).
  - Keeping the LDO: its ±2% accuracy and supply-noise rejection handle all of the above.

**Recommendation:** keep U9 on v0.2. Only remove it if a scope measurement at the VL53L9 pins while it is ranging (AC-coupled, short ground spring) shows the 3.3 V rail staying above about 3.15 V.

---

## ✅ Checked and correct

**Pin assignments**
- Every MCU pin matches the firmware: UART4 on PA0/PA1, TIM5_CH3 on PA2, TIM5_CH2 on PB5, I3C1 on PA8/PB4, SPI1 on PA4–PA7, MCO2 at 16 MHz on PA9, SWD on PA13/PA14/PB3.

**ESD protection**
- RCLAMP0522P-ES (U4):
  - Pins 1 and 2 are the two lines, pins 5 and 6 are unconnected pass-through pads, pins 3 and 4 are GND.
  - The schematic wiring (1+6 = D−, 2+5 = D+) is correct.
- TPD4E05U06 from TECH PUBLIC (U10):
  - The pin layout is the same as TI's.
  - The pass-through pins 10, 9, 7 and 6 are correctly tied to D1+, D1−, D2+ and D2−.

**Level shifting**
- LSF0102DCH is a real Nexperia part (VSSOP8, SOT765-1), with the same pinout as TI's LSF0102DCU.
- The 200k bias on VREF_B/EN is correct.
- The three SN74LVC1T45s have the correct direction (DIR = GND, B→A) and supply sides for CLK, XSHUT and INTR.
- XSHUT has a 10k pull-down on the MCU side, and INTR has a 10k pull-up to 1.8 V.

**Clock**
- Crystal TAXM16M4RCBCCT2T: 9 pF load, ±10 ppm tolerance, ±20 ppm stability, 40 Ω ESR max.
- The 10 pF capacitors suit it, and it meets the VL53L9's ±100 ppm AP_CLK requirement.

**Power**
- RT9013: the 1.2 V version exists (C58464), and the pinout (1 VIN, 2 GND, 3 EN, 4 NC, 5 VOUT) is correct for the Richtek and TECH PUBLIC parts.
- SGM6013 ratings, apart from the pinout question in blocker 2: 800 mA output, 1.6 MHz, 100% duty cycle, 2.5–5.5 V input.
- L1 (WIP252012P-2R2ML, 2.2 µH) matches the SGM6013 test circuit and has plenty of current margin: Isat 2.73 A min, DCR 98 mΩ max.
- FB1 (BLM18KG102SN1D) is rated 1 A, with 0.2 Ω DCR.

**USB and connectors**
- J1 (GT-USB-7010ASV) is a 16-pin USB 2.0 receptacle rated 3 A.
- CC1 and CC2 have 5.1k pull-downs.
- D+ and D− are connected on both sides of the connector.

**Decoupling and IMU**
- VL53L9 decoupling values match ST's reference schematic.
- On the IMU, SDx and SCx are tied to GND and the OCS_Aux/SDO_Aux pins are left open, as the datasheet allows.

## Datasheets used

- [SGMICRO SGM6013](https://atta.szlcsc.com/upload/public/pdf/source/20221014/57C029ED85C62C4300C9365D925B6B38.pdf)
- [ElecSuper RCLAMP0522P-ES](https://atta.szlcsc.com/upload/public/pdf/source/20240905/03270CC5A14BF43B8DA1D96397A8C95E.pdf)
- [TI TPD4E05U06](https://www.ti.com/lit/ds/symlink/tpd4e05u06.pdf)
- [TECH PUBLIC TPD4E05U06DQAR](https://datasheet.lcsc.com/datasheet/pdf/ab8e1c1ac1bf65d51726c1627bc12cc1.pdf)
- [Nexperia PESD5V0S1UL](https://datasheet.lcsc.com/datasheet/pdf/76f946870adfd6faf2e18ffb33c23124.pdf)
- [Nexperia LSF0102](https://datasheet.lcsc.com/datasheet/pdf/b130c507fd7156d6363fbeb05cba6b3e.pdf)
- [TI LSF0102](https://www.ti.com/lit/ds/symlink/lsf0102.pdf)
- [Murata BLM18KG102SN1D](https://static.chipdip.ru/lib/195/DOC017195583.pdf)
- VL53L9CX: `doc/DS_vl53l9cx.pdf`
- [AN2606, Introduction to system memory boot mode on STM32 MCUs](https://www.st.com/resource/en/application_note/an2606-introduction-to-system-memory-boot-mode-on-stm32-mcus-stmicroelectronics.pdf) (Rev 71, §11 STM32C55xxx/562xx, Table 2 Pattern 19)
- [How to use boot selection in STM32C5 (ST Community)](https://community.st.com/stm32-mcus-60/how-to-use-boot-selection-in-stm32c5-167115)
- [STM32CubeProgrammer v2.22.0 release note](https://www.st.com/resource/en/release_note/rn0109-stm32cubeprogrammer-release-v2220-stmicroelectronics.pdf)
- RT9013, BAT54C, WIP252012P-2R2ML, TAXM16M4RCBCCT2T and GT-USB-7010ASV: LCSC datasheets for C58464, C22435116, C916424, C964122, C133335 and C2988369
