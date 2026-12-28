/* The music of the arena session stays in flash. */
.section .rodata.virtual_arena, "a"
.balign 4
.global arena_music
.global arena_music_end
arena_music:
.incbin "../../tests/data/mp3/cbr128.mp3"
arena_music_end:

/* Backing data for /apps on the virtual card, outside the installed apps partition. */
.balign 4
.global arena_gb, arena_gb_end, arena_snes, arena_snes_end
arena_gb:
.incbin "../../build/s3/boot/apps/gameboy.app"
arena_gb_end:
.balign 4
arena_snes:
.incbin "../../build/s3/boot/apps/snes.app"
arena_snes_end:
