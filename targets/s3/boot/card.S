/* Linked only into the QEMU keyboard and card fixture. */
.section .data.virtual_card, "aw"
.balign 4
.global update_file
.global update_end
update_file:
.incbin "../../build/s3/update/fixture.update"
update_end:
