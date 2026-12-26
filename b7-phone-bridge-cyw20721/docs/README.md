# Documents - B7 Phone Bridge for 4 watches, CYW20721 Rev A

| Document | For whom | Files |
|---|---|---|
| Datasheet | everybody: data, pins, sizes, limits | `B7-Phone-Bridge-Datasheet` .docx .pdf |
| Slides (13) | showing the project to others | `B7-Phone-Bridge-Slides` .pptx .pdf |
| User manual | the person who uses the board | `User-Manual` .docx .pdf |
| Hardware design | electronics people | `Hardware-Design` .docx .pdf |
| Development environment | programmers: install, build, write the chip, see the log | `Development-Environment` .docx .pdf |
| Software manual | programmers: how the program works | `Software-Manual` .docx .pdf |
| Test plan | first start of the first boards, with empty result fields | `Test-Plan` .docx .pdf |
| Diagrams (12) | use them in your own documents | `diagrams/` .svg .png |
| Datasheets of the parts | electronics people | `datasheets/` |

Edit the .docx and .pptx files directly. Or change the text in `tools/` and make all files again:

    python3 tools/board_map.py                  # diagrams, needs KiCad 7
    export NODE_PATH=<folder with the npm packages docx, pptxgenjs, sharp>
    node tools/png.js; node tools/docs.js; node tools/slides.js

Making them again overwrites changes you made by hand. PDF: open the file in Word or LibreOffice and export it.
