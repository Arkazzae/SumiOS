; Firefly, an original HuCard. Move the frog to catch the falling lights.
.setcpu "HuC6280"
.segment "CODE"
frog = $2000
star = $2001
height = $2002
points = $2003
table = $2200

.macro reg index, value
    st0 #index
    st1 #<value
    st2 #>value
.endmacro

reset:
    sei
    csh
    cld
    ldx #$ff
    txs
    lda #$ff
    tam #1
    lda #$f8
    tam #2
    lda #1
    tam #4
    lda #2
    tam #8
    lda #3
    tam #16
    reg 5,0
    reg 9,0
    reg 11,$041f
    reg 12,$0f02
    reg 13,223
    reg 14,12
    stz $0400
    stz $0402
    stz $0403
    tia colors,$0404,32
    stz $0402
    lda #1
    sta $0403
    tia colors,$0404,32
    reg 0,$0400
    st0 #2
    tia $4000,2,$4000
    reg 0,0
    st0 #2
    tia $8000,2,$0700
    reg 0,$3000
    st0 #2
    tia $9000,2,256
    reg 0,$3400
    st0 #2
    ldx #0
clear:
    st1 #0
    st2 #0
    dex
    bne clear
    tii initial,table,16
    lda #120
    sta frog
    sta star
    lda #40
    sta height
    stz points
    stz $0800
    lda #$ff
    sta $0801
    sta $0805
    lda #$40
    sta $0804
    stz $0804
    lda #140
    sta $0802
    stz $0803
    ldx #31
wave:
    stx $0806
    dex
    bpl wave
    reg 15,$10
    reg 19,$3400
    reg 5,$c8
wait:
    lda a:$0000
    and #32
    beq wait
    stz $0804
    lda #1
    sta $1000
    lda #3
    sta $1000
    lda #1
    sta $1000
    nop
    nop
    lda $1000
    tax
    and #8
    bne right
    lda frog
    beq right
    dec frog
    dec frog
right:
    txa
    and #2
    bne fall
    lda frog
    cmp #240
    beq fall
    inc frog
    inc frog
fall:
    inc height
    lda height
    cmp #184
    bcc draw
    lda frog
    sec
    sbc star
    clc
    adc #13
    cmp #27
    bcs miss
    lda #$9d
    sta $0804
    inc points
    lda points
    cmp #10
    bcc spawn
miss:
    stz points
spawn:
    lda #40
    sta height
    lda star
    clc
    adc #52
    bcs wrap
    cmp #241
    bcc ready
wrap:
    sec
    sbc #240
ready:
    sta star
draw:
    lda frog
    jsr position
    sta table+2
    stx table+3
    lda star
    jsr position
    sta table+10
    stx table+11
    lda height
    clc
    adc #64
    sta table+8
    reg 0,$3400
    st0 #2
    tia table,2,16
    reg 0,93
    st0 #2
    lda points
    clc
    adc #64
    sta a:$0002
    st2 #0
    jmp wait
position:
    ldx #0
    clc
    adc #32
    bcc low
    inx
low:
    rts
colors:
    .incbin "palette"
initial:
    .word 248,152,$180,$80,104,152,$182,$80
.segment "VECTOR"
    .word reset,reset,reset,reset,reset
