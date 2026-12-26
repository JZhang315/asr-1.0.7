# Evaluation tools for the CYW20721

Start with `Evaluation-Guide.pdf` (short, simple English).

| Folder | Content |
|---|---|
| `tools/btsdk-host-apps-bt-ble/client_control/` | ClientControl: controls the evaluation kit from the PC. Windows: `Windows/ClientControl.exe`, Linux: `Linux64/RunClientControl.sh` |
| `tools/btsdk-utils/BTSpy/` | BTSpy: shows the Bluetooth messages. Windows: `Windows/BTSpy.exe`, Linux: `Linux64/RunBtSpy.sh` |
| `tools/btsdk-utils/wmbt/` | wmbt: radio test, `bin/Windows/wmbt.exe` |
| `examples/` | "Audio Gateway" example, older sound examples, pin settings of the kit |
| `manuals/` | manuals of the kit, the chip and ModusToolbox |

- ModusToolbox (compiler, editor, tools) is in the folder `../../modustoolbox`. Only its Setup program needs a login at Infineon (free account):
  https://softwaretools.infineon.com/tools/com.ifx.tb.tool.modustoolboxsetup
- The example "Audio Gateway" can hold only 2 headsets (`HCI_CONTROL_AG_NUM_SCB` = 2), so it cannot show if 4 B7 work.
- These programs work with the evaluation kit, not with our board: our program does not use the HCI control protocol.
- All files are from Infineon (github.com/Infineon and infineon.com), downloaded on 2026-12-26. Versions: `versions.txt`.
  They belong to Infineon; see the LICENSE.txt files. Use them only with Infineon chips and do not publish them again.
