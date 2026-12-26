; Orbit Rush. NROM, 16 KiB program, 8 KiB patterns, one controller.
.segment "HEADER"
.byte "NES", $1a, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0

.segment "ZEROPAGE"
map:     .res 2
pad:     .res 1
tapped:  .res 1
seed:    .res 1
frame:   .res 1
wave:    .res 1
rocks:   .res 1
score:   .res 4
best:    .res 4
px:      .res 1
py:      .res 1
lives:   .res 1
charge:  .res 1
active:  .res 1
cool:    .res 1
grace:   .res 1
speed:   .res 1
ox:      .res 3
oy:      .res 3
gone:    .res 3
index:   .res 1
slot:    .res 1
sx:      .res 1
sy:      .res 1
colour:  .res 1
pattern: .res 1
columns: .res 1

.segment "CODE"
.proc reset
    sei
    cld
    ldx #$ff
    txs
    inx
    stx $2000
    stx $2001
    stx $4010
    lda #$40
    sta $4017
    jsr vsync
    lda #0
:   sta 0,x
    inx
    bne :-
    lda #$52
    sta seed
    jsr vsync
    lda #1
    sta $4015
    lda #0
    sta $4001
    lda #>title
    jsr screen
    lda #115
    sta px
    lda #123
    sta py
    jsr ship
    jsr ready
.endproc

.proc launch
    lda #0
    ldx #3
:   sta score,x
    dex
    bpl :-
    sta active
    sta cool
    sta grace
    sta frame
    sta wave
    sta rocks
    ldx #2
:   sta gone,x
    lda startX,x
    sta ox,x
    lda startY,x
    sta oy,x
    lda #0
    dex
    bpl :-
    lda #48
    sta px
    lda #110
    sta py
    lda #3
    sta lives
    lda #2
    sta speed
    lda #96
    sta charge
    lda #>field
    jsr screen
loop:
    jsr input
    jsr steer
    jsr advance
    jsr draw
    jsr vsync
    jsr dma
    jsr hud
    jsr show
    inc frame
    bne :+
    lda speed
    cmp #5
    bcs :+
    ; Four speed steps, each lasting 512 frames.
    inc wave
    lda wave
    and #1
    bne :+
    inc speed
:   lda lives
    bne loop
.endproc

.proc finish
    ldx #0
:   lda score,x
    cmp best,x
    bcc done
    bne copy
    inx
    cpx #4
    bne :-
    beq done
copy:
    lda score,x
    sta best,x
    inx
    cpx #4
    bne copy
done:
    lda #>over
    jsr screen
    lda #$21
    sta $2006
    lda #$d1
    sta $2006
    jsr points
    lda #$22
    sta $2006
    lda #$11
    sta $2006
    ldx #0
:   lda best,x
    ora #$30
    sta $2007
    inx
    cpx #4
    bne :-
    jsr ready
    jmp launch
.endproc

.proc ready
:   jsr vsync
    jsr dma
    jsr show
    jsr random
    jsr input
    lda tapped
    and #$90
    beq :-
    rts
.endproc

.proc input
    lda pad
    eor #$ff
    sta tapped
    lda #1
    sta $4016
    lda #0
    sta $4016
    ldx #8
:   lda $4016
    lsr a
    rol pad
    dex
    bne :-
    lda tapped
    and pad
    sta tapped
    rts
.endproc

.proc steer
    lda grace
    beq :+
    dec grace
:   lda pad
    and #8
    beq :+
    lda py
    cmp #39
    bcc :+
    sbc #3
    sta py
:   lda pad
    and #4
    beq :+
    lda py
    cmp #210
    bcs :+
    adc #3
    sta py
:   lda pad
    and #2
    beq :+
    lda px
    cmp #19
    bcc :+
    sbc #3
    sta px
:   lda pad
    and #1
    beq :+
    lda px
    cmp #209
    bcs :+
    adc #3
    sta px
:   lda #0
    sta active
    bit pad
    bpl release
    lda cool
    bne recharge
    lda charge
    beq empty
    dec charge
    inc active
    rts
empty:
    inc cool
    rts
release:
    sta cool
recharge:
    lda frame
    and #1
    bne done
    lda charge
    cmp #96
    bcs done
    inc charge
done:
    rts
.endproc

.proc random
    lda seed
    asl a
    bcc :+
    eor #$1d
:   sta seed
    rts
.endproc

.proc advance
    ldx #2
loop:
    stx index
    lda ox,x
    sec
    sbc speed
    bcc spawn
    sta ox,x
    lda gone,x
    bne next
    lda ox,x
    sec
    sbc px
    clc
    adc #10
    cmp #30
    bcs next
    lda oy,x
    sec
    sbc py
    clc
    adc #11
    cmp #23
    bcs next
    inc gone,x
    cpx #2
    beq gold
    lda active
    bne smash
    lda grace
    bne next
    dec lives
    lda #80
    sta grace
    lda #$ef
    jsr blip
    jmp next
gold:
    jsr plus
    jsr plus
    jsr plus
    jsr plus
    lda #96
    sta charge
    lda #0
    sta cool
smash:
    jsr plus
    lda #$50
    jsr blip
    jmp next
spawn:
    ; Every third rock lines up with the ship. The pilot has time to move.
    cpx #2
    beq scatter
    inc rocks
    lda rocks
    cmp #3
    bne scatter
    lda #0
    sta rocks
    lda py
    jmp place
scatter:
    jsr random
    cmp #170
    bcc :+
    sbc #166
:   clc
    adc #40
place:
    sta oy,x
    lda #238
    sta ox,x
    lda #0
    sta gone,x
next:
    ldx index
    dex
    bmi done
    jmp loop
done:
    rts
.endproc

.proc plus
    ldx #3
:   inc score,x
    lda score,x
    cmp #10
    bcc done
    lda #0
    sta score,x
    dex
    bpl :-
done:
    rts
.endproc

; One short pulse, timed by the APU's envelope and length counter.
.proc blip
    sta $4002
    lda #$82
    sta $4000
    lda #$18
    sta $4003
    rts
.endproc

.proc draw
    jsr clear
    lda grace
    and #4
    bne :+
    jsr ship
:   ldx #0
loop:
    stx index
    lda gone,x
    bne next
    lda ox,x
    sta sx
    lda oy,x
    sta sy
    cpx #2
    beq star
    lda #1
    sta colour
    lda #2
    sta columns
    lda #6
    jsr block
    jmp next
star:
    lda #2
    sta colour
    lda #10
    sta pattern
    jsr single
next:
    ldx index
    inx
    cpx #3
    bne loop
    rts
.endproc

.proc ship
    lda px
    sta sx
    lda py
    sta sy
    lda #3
    sta columns
    lda active
    beq :+
    lda #3
:   sta colour
    lda #0
.endproc

.proc block
    sta pattern
    ldy #2
row:
    lda sx
    pha
    ldx columns
:   jsr single
    inc pattern
    lda sx
    clc
    adc #8
    sta sx
    dex
    bne :-
    pla
    sta sx
    lda sy
    clc
    adc #8
    sta sy
    dey
    bne row
    rts
.endproc

.proc single
    txa
    pha
    ldx slot
    lda sy
    sta $200,x
    lda pattern
    sta $201,x
    lda colour
    sta $202,x
    lda sx
    sta $203,x
    txa
    clc
    adc #4
    sta slot
    pla
    tax
    rts
.endproc

.proc vsync
:   bit $2002
    bpl :-
    rts
.endproc

.proc screen
    sta map+1
    lda #0
    sta map
    sta $2001
    sta $2000
    bit $2002
    lda #$3f
    sta $2006
    lda #0
    sta $2006
    ldx #0
:   lda palette,x
    sta $2007
    inx
    cpx #32
    bne :-
    lda #$20
    sta $2006
    lda #0
    sta $2006
    ldx #4
    ldy #0
:   lda (map),y
    sta $2007
    iny
    bne :-
    inc map+1
    dex
    bne :-
.endproc

.proc clear
    lda #0
    sta slot
    tax
    lda #$ff
:   sta $200,x
    inx
    bne :-
    rts
.endproc

.proc dma
    lda #0
    sta $2003
    lda #2
    sta $4014
    rts
.endproc

.proc show
    lda #8
    sta $2000
    lda #0
    sta $2005
    sta $2005
    lda #$1e
    sta $2001
    rts
.endproc

.proc hud
    lda #$20
    sta $2006
    lda #$48
    sta $2006
    jsr points
    lda #$20
    sta $2006
    lda #$55
    sta $2006
    lda charge
    ldx #6
:   cmp #1
    bcc depleted
    pha
    lda #4
    sta $2007
    pla
    sec
    sbc #16
    bcs again
    lda #0
    beq again
depleted:
    lda #5
    sta $2007
    lda #0
again:
    dex
    bne :-
    lda #0
    sta $2007
    ldx #0
:   lda #0
    cpx lives
    bcs :+
    lda #6
:   sta $2007
    inx
    cpx #3
    bne :--
    rts
.endproc

.proc points
    ldx #0
:   lda score,x
    ora #$30
    sta $2007
    inx
    cpx #4
    bne :-
    rts
.endproc

.segment "RODATA"
title: .incbin "title"
field: .incbin "field"
over:  .incbin "over"
startX: .byte 227, 124, 160
startY: .byte 109, 57, 114
palette:
.byte $0f,$01,$21,$30, $0f,$16,$27,$30, $0f,$12,$22,$30, $0f,$15,$25,$30
.byte $0f,$16,$21,$30, $0f,$06,$16,$37, $0f,$27,$28,$30, $0f,$1a,$2a,$30

.segment "VECTORS"
.word reset, reset, reset
.segment "CHR"
.incbin "tiles"
