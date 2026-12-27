.section .rodata.nxgo_image, "a", %progbits
.balign 16
.global nxgo_image
nxgo_image:
.incbin NXGO_SERVER
.global nxgo_image_end
nxgo_image_end:
