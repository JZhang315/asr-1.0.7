# Altium Designer files - B7 Phone Bridge, CYW20721 Rev A

Open `B7-Phone-Bridge-CYW20721.PrjPcb` in Altium Designer. It contains:
- `B7-Phone-Bridge-CYW20721.SchDoc` - the complete circuit, one A2 sheet, drawn with wires
- `B7-Phone-Bridge-CYW20721.PcbDoc` - the finished PCB: 32 x 59 mm, 2 layers, 127 footprints, routed, ground areas poured, design rules set

`schematic-preview.pdf` and `pcb-preview.png` show how it should look.

## Important: not yet opened in Altium itself
These files were made by a program, on a computer without Altium. They were checked with KiCad's Altium reader:
all 350 connected pins and 127 parts of the schematic, and all pads, tracks, vias and parts of the PCB, are the same as in the original design.
So do this first:
1. Open the project. Compare with the two preview files.
2. Schematic: Project > Validate PCB Project. PCB: Tools > Polygon Pours > Repour All, then Tools > Design Rule Check.
3. Design > Update PCB Document: it should not want to change nets or parts. It may offer to add "Supply Nets" rules; that is fine.

If a file does not open: File > Import Wizard > KiCad Design Files, and choose `../kicad/b7-phone-bridge-cyw20721.kicad_pro`
(needs the KiCad Importer extension). Please also note the error message.

## Good to know
- Libraries: Design > Make PCB Library and Design > Make Schematic Library create them from these files.
- 28 part names are hidden on the silkscreen because there is no room. They are on the layer "Assembly Top".
- Rule `Isolation_LINE_to_USB_side` keeps 4 mm between the phone line and the USB side. Do not switch it off.
- The antenna joins its feed and ground on purpose. Two rules allow this only for AE1.
- There are no 3D models.
- For the factory use `../manufacturing/`. These files are the same design.

`tools/build.sh` makes the files again from the KiCad design and checks them (needs KiCad 7).
The empty start files in `tools/` come from the AltiumSharp project (MIT licence, see `tools/blank-files-LICENSE.txt`).
