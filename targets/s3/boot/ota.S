/* Only the QEMU installer fixture sees a file in mapped read-only memory. */
.section .rodata.virtual_update, "a"
.balign 4
.global native_file
.global native_end
native_file:
.incbin "../../build/s3/boot/with-apps/ota/first.s3u"
native_end:
