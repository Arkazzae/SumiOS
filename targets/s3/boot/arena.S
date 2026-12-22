/* The music of the arena session stays in flash. */
.section .rodata.virtual_arena, "a"
.balign 4
.global arena_music
.global arena_music_end
arena_music:
.incbin "../../tests/data/mp3/cbr128.mp3"
arena_music_end:
