/* The test guest as the file on the virtual card of flow.c. It stays in flash. */
.section .rodata.guest_on_card, "a"
.balign 4
.global guest_on_card, guest_on_card_end
guest_on_card:
.incbin "../../build/s3/guest/file.bin"
guest_on_card_end:
