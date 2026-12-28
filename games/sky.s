; Sky Post. One 32 KiB LoROM bank, native mode with 8-bit A and 16-bit X/Y.
.setcpu "65816"
phase = $00
px = $01
py = $02
score = $03
lives = $04
tick = $05
best = $06
grace = $07
pad = $08
last = $09
seed = $0a
speed = $0b
ox = $10
oy = $14
oam = $0200

.segment "CODE"
.a8
.i16
reset:
  sei
  clc
  xce
  rep #$38
  .a16
  ldx #$1fff
  txs
  lda #0
  tcd
  sep #$20
  .a8
  lda #$80
  sta $2100
  stz $4200
  stz $420c
  ldx #$03ff
: stz $00,x
  dex
  bpl :-
  lda #1
  sta $2105
  lda #$62              ; OBJ base $4000 words, 16x16 and 32x32
  sta $2101
  lda #$11
  sta $210b
  lda #12
  sta $2108
  lda #$13
  sta $212c
  stz $212d
  stz $2130
  stz $2131
  stz $2133
  stz $210d
  stz $210d
  stz $210f
  stz $210f
  lda #$ff
  sta $210e
  sta $210e
  sta $2110
  sta $2110

  ; DMA maps and planar tiles into VRAM, then both palettes into CGRAM.
  lda #$80
  sta $2115
  ldx #0
  stx $2116
  ldx #$1801
  stx $4300
  stz $4304
  ldx #maps
  stx $4302
  ldx #sprites-maps
  stx $4305
  lda #1
  sta $420b
  ldx #$4000
  stx $2116
  ldx #sprites
  stx $4302
  ldx #palette-sprites
  stx $4305
  sta $420b
  stz $2121
  ldx #$2200
  stx $4300
  ldx #palette
  stx $4302
  ldx #512
  stx $4305
  sta $420b
  ldx #0
  lda #224
: sta oam+1,x
  inx
  inx
  inx
  inx
  cpx #512
  bne :-
  jsr restart
  stz phase
  lda #113
  sta px
  lda #101
  sta py
  jsr show
  lda #$0f
  sta $2100
  lda #$81
  sta $4200
: wai
  bra :-

restart:
  lda #1
  sta phase
  lda #3
  sta lives
  lda #36
  sta px
  lda #100
  sta py
  lda #$59
  sta seed
  stz grace
  stz score
  ldx #3
: lda spawn,x
  sta ox,x
  lda altitude,x
  sta oy,x
  dex
  bpl :-
  rts

nmi:
  lda $4210
  ; Wait until the automatic joypad read has completed.
  ldx #32
: dex
  bne :-
: lda $4212
  lsr
  bcs :-
  lda pad
  sta last
  lda $4219
  sta pad
  inc tick
  lda phase
  cmp #1
  beq fly
  lda last
  eor #$ff
  and pad
  and #$90
  beq done
  jsr restart
done:
  jsr show
  rti

fly:
  lda grace
  beq :+
  dec grace
: lda pad
  bit #8
  beq :+
  ldx #0
  lda py
  cmp #28
  bcc :+
  dec py
  dec py
: lda pad
  bit #4
  beq :+
  lda py
  cmp #190
  bcs :+
  inc py
  inc py
: lda pad
  bit #2
  beq :+
  lda px
  cmp #12
  bcc :+
  dec px
  dec px
: lda pad
  bit #1
  beq :+
  lda px
  cmp #208
  bcs :+
  inc px
  inc px

: lda score
  lsr
  lsr
  lsr
  cmp #3
  bcc :+
  lda #3
: clc
  adc #2
  sta speed
  ldx #0
next:
  lda ox,x
  sec
  sbc speed
  bcc reset_object
  sta ox,x
  sec
  sbc px
  clc
  adc #11
  cmp #38
  bcs advance
  lda oy,x
  sec
  sbc py
  clc
  adc #13
  cmp #26
  bcs advance
  cpx #2
  bcs hit
  lda score
  cmp #99
  bcs reset_object
  inc score
  lda score
  cmp best
  bcc reset_object
  sta best
  bra reset_object
hit:
  lda grace
  bne advance
  lda #60
  sta grace
  dec lives
  bne reset_object
  inc phase
reset_object:
  lda #248
  sta ox,x
  lda seed
  asl
  bcc :+
  eor #$1d
: sta seed
  and #127
  clc
  adc #45
  sta oy,x
advance:
  inx
  cpx #4
  bne next
  jmp done

; Paint the two digits directly into the active overlay.
digits:
  ldy #0
: cmp #10
  bcc :+
  sbc #10
  iny
  bra :-
: pha
  tya
  clc
  adc #1
  sta $2118
  stz $2119
  pla
  clc
  adc #1
  sta $2118
  stz $2119
  rts
show:
  ldx #0
  lda phase
  asl
  asl
  sta $2107
  sta $2117
  lda #$4a
  sta $2116
  lda score
  jsr digits
  lda #$5a
  sta $2116
  lda best
  jsr digits
  lda #$50
  sta $2116
  lda lives
  clc
  adc #1
  sta $2118
  stz $2119
  lda px
  sta oam
  clc
  adc #16
  sta oam+4
  lda #2
  sta oam+6
  lda #$30
  sta oam+3
  sta oam+7
  lda grace
  and #4
  beq :+
  lda #224
  bra :++
: lda py
: sta oam+1
  sta oam+5
  ldy #8
paint_object: lda ox,x
  sta oam,y
  lda oy,x
  pha
  lda phase
  cmp #1
  beq :+
  pla
  lda #224
  bra :++
: pla
: sta oam+1,y
  lda #4
  cpx #2
  bcc :+
  lda #6
: sta oam+2,y
  lda #$30
  sta oam+3,y
  iny
  iny
  iny
  iny
  inx
  cpx #4
  bne paint_object
  ldx #0
  stx $2102
  ldx #$0400
  stx $4300
  ldx #oam
  stx $4302
  ldx #544
  stx $4305
  lda #1
  sta $420b
  rts
trap:
  rti
spawn: .byte 152,246,94,199
altitude: .byte 101,65,58,150

.segment "DATA"
maps: .incbin "maps"
      .incbin "tiles"
sprites: .incbin "objects"
palette: .incbin "palette"

.segment "HEADER"
.byte "SKY POST             "
.byte $20,0,5,0,1,$33,0
.word 0,$ffff
.word 0,0,trap,trap,trap,nmi,0,trap
.word 0,0,trap,0,trap,nmi,reset,trap
