// The Open Sans TTFs the reader rasterizes on the device (ReaderFonts.cpp).
// Open Sans is licensed under the SIL Open Font License 1.1.
// Paths are relative to the project directory, where PlatformIO runs the
// assembler.
#if BOOK32_READER_TTF

    .section .rodata.reader_ttf, "a"

    .balign 4
    .global reader_ttf_open_sans_regular
reader_ttf_open_sans_regular:
    .incbin "Open_Sans/static/OpenSans-Regular.ttf"
    .global reader_ttf_open_sans_regular_end
reader_ttf_open_sans_regular_end:

    .balign 4
    .global reader_ttf_open_sans_bold
reader_ttf_open_sans_bold:
    .incbin "Open_Sans/static/OpenSans-Bold.ttf"
    .global reader_ttf_open_sans_bold_end
reader_ttf_open_sans_bold_end:

#endif
