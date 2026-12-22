/* Linked before ram.ld. Keep the flash, MMU, interrupt and startup
 * paths in IRAM. Code and constants share physical pages in the S3 MMU. */
SECTIONS {
    .irom 0x42100000 : {
        *s3shell-*.o(.literal .literal.* .text .text.* .iram1.text)
        *-vault*.c.o(.literal .literal.* .text .text.*)
        *-hid.c.o(.literal .literal.* .text .text.*)
        *-otg.c.o(.literal .literal.* .text .text.*)
        *-turn.c.o(.literal .literal.* .text .text.*)
        *-tour.c.o(.literal .literal.* .text .text.*)
        *-absent.c.o(.literal .literal.* .text .text.*)
        /* The keyboard of a scripted session, and the Portal session's host. */
        *(.text.s3_key_typing .text.session_*)
        /* Reads answers of the network and settings, never against a deadline. */
        *-json.c.o(.literal .literal.* .text .text.*)
        *(.text.hid_* .text.s3_hid_* .text.otg_* .text.usb_model_* .text.files_fixture)
        *(.text.vault_* .text.s3_vault_* .text.s3_ghash)
        *-clock.c.o(.text.s3_clock_codes .text.code_for .text.offset)
        *(.text.s3_home_* .text.shell_* .text.s3_voice_* .text.s3_notes_* .text.note_* .text.voices_* .text.s3_temp_* .text.s3_files_* .text.s3_play_* .text.s3_stream_* .text.s3_crash_* .text.s3_played_*)
        *(.text.s3_transfer_* .text.transfer_*)
        *(.text.s3_apps_* .text.s3_app_open .text.s3_app_run .text.s3_app_opening .text.s3_app_waiting .text.s3_app_close .text.page_free .text.s3_official_named .text.official_named_*)
        *(.text.ota_* .text.card_* .text.s3_guard_boot .text.s3_guard_start .text.s3_store_erase)
        *(.text.s3_guard_watch .text.s3_stack_used .text.s3_stack_report)
        *(.text.s3_launch* .text.s3_tool_*)
        *(.text.render .text.render.* .text.dispatch_event .text.dispatch_event.*)
        /* What composes a picture's views. The display driver stays in RAM. */
        *(.text.view .text.view.* .text.crash_view .text.s3_strip .text.s3_whole)
        *(.text.gfx_* .text.ui_* .text.player_*)
        *(.text.city_* .text.find_* .text.os_city_* .text.s3_wall_* .text.s3_city_*)
        *(.text.s3_strto* .text.s3_decimal .text.s3_snprintf)
        *(.text.os_* .text.volume_* .text.fat_* .text.blocks_* .text.sd_* .text.file_*)
        *libm.a:*(.literal .literal.* .text .text.*)
        . = ALIGN(16);
    }
    .drom (0x3c100000 + SIZEOF(.irom)) : {
        *(.rodata*)
        . = ALIGN(16);
    }
    ASSERT(SIZEOF(.irom) > 0 && SIZEOF(.drom) > 0, "missing mapped content")
    ASSERT(SIZEOF(.irom) + SIZEOF(.drom) <= 0x260000, "mapped payload outside slot")
}
