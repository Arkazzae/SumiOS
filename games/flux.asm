; Flux Flip. Original ROM-only monochrome Game Boy game.
; Align the two rails with rows 4 and 15. All object coordinates include
; the display controller's offsets of 8 on X and 16 on Y.
DEF TOP EQU 48
DEF FLOOR_Y EQU 120
DEF PLAYER_X EQU 42
DEF GAP EQU 96

SECTION "Entry", ROM0[$100]
    nop
    jp Boot
SECTION "Cartridge", ROM0[$134]
    db "FLUX FLIP"
    ds $150 - @, 0

SECTION "Work", WRAM0[$c000]
Score: ds 3
Record: ds 3
Held: ds 1
Pressed: ds 1
HeroY: ds 1
Goal: ds 1
Speed: ds 1
Passed: ds 1
Seed: ds 1
Tick: ds 1
; X, which rail has the spikes, bonus still available.
BarrierA: ds 3
BarrierB: ds 3
Shadow: ds 60
EndWork:

SECTION "Logic", ROM0[$150]
Boot:
    di
    ld sp, $dfff
    ldh a, [$ff40]
    bit 7, a
    call nz, WaitFrame
    xor a
    ldh [$ff40], a
    ldh [$ff42], a
    ldh [$ff43], a
    ld hl, Score
    ld b, EndWork - Score
.clear
    ld [hli], a
    dec b
    jr nz, .clear
    ld a, $e4
    ldh [$ff47], a
    ldh [$ff48], a
    ld a, $80
    ldh [$ff26], a
    ld a, $77
    ldh [$ff24], a
    ld a, $22
    ldh [$ff25], a
    ld hl, Tiles
    ld de, $8000
    ld bc, 4096
    call Copy
    ld hl, Title
    call Screen
    call Light
    ld a, $b3
    ld [Seed], a
    call Ready

Restart:
    xor a
    ld [Score], a
    ld [Score+1], a
    ld [Score+2], a
    ld [Passed], a
    ld [Tick], a
    ld a, FLOOR_Y
    ld [HeroY], a
    ld [Goal], a
    ld a, 2
    ld [Speed], a
    ld a, 152
    ld [BarrierA], a
    ld a, 152 + GAP
    ld [BarrierB], a
    ld a, FLOOR_Y
    ld [BarrierA+1], a
    ld a, TOP
    ld [BarrierB+1], a
    ld a, 1
    ld [BarrierA+2], a
    ld [BarrierB+2], a
    ld hl, Field
    call Screen
    ld de, $9800 + 32 + 16
    ld hl, Record
    call Digits
    call Light

Play:
    call ReadPad
    and 1
    jr z, .travel
    ld a, [Goal]
    xor TOP ^ FLOOR_Y
    ld [Goal], a
    ld a, $92
    call Beep
.travel
    ld a, [Goal]
    ld b, a
    ld a, [HeroY]
    cp b
    jr z, .objects
    jr c, .fall
    sub 6
    jr .save
.fall
    add 6
.save
    ld [HeroY], a
.objects
    ld hl, BarrierA
    call Advance
    jr c, Finished
    ld hl, BarrierB
    call Advance
    jr c, Finished
    ld hl, Tick
    inc [hl]
    call Player
    ld hl, BarrierA
    call Barrier
    ld hl, BarrierB
    call Barrier
    call WaitFrame
    ; Fifteen objects, copied while the display is in vertical blank.
    ld hl, Shadow
    ld de, $fe00
    ld b, 60
.copy
    ld a, [hli]
    ld [de], a
    inc e
    dec b
    jr nz, .copy
    ld hl, Score
    ld de, $9800 + 32 + 5
    call Digits
    jr Play

Finished:
    ld a, $20
    call Beep
    call WaitFrame
    ld hl, Over
    call Screen
    ld hl, Record
    ld de, Score
    ld b, 3
.compare
    ld a, [de]
    cp [hl]
    jr c, .done
    jr nz, .update
    inc hl
    inc de
    dec b
    jr nz, .compare
    jr .done
.update
    ld hl, Score
    ld de, Record
    ld bc, 3
    call Copy
.done
    ld hl, Score
    ld de, $9800 + 9 * 32 + 10
    call Digits
    ld hl, Record
    ld de, $9800 + 11 * 32 + 11
    call Digits
    call Light
    call Ready
    jp Restart

; Move a pair of spikes and a crystal. Return carry on impact.
Advance:
    ld a, [Speed]
    ld b, a
    ld a, [hl]
    sub b
    jr nc, .check
    add 2 * GAP
    ld [hli], a
    call Random
    and 4
    ld a, TOP
    jr z, .reset
    ld a, FLOOR_Y
.reset
    ld [hli], a
    ld [hl], 1
    or a
    ret
.check
    ld [hli], a
    cp PLAYER_X - 12
    jr c, .past
    cp PLAYER_X + 12
    jr nc, .safe
    ld a, [HeroY]
    ld b, a
    ld a, [hli]
    cp TOP
    jr z, .upper
    ld a, b
    cp FLOOR_Y - 10
    jr nc, .hit
    cp TOP + 10
    jr c, .bonus
    jr .safe
.upper
    ld a, b
    cp TOP + 11
    jr c, .hit
    cp FLOOR_Y - 9
    jr c, .safe
.bonus
    ld a, [hl]
    and a
    ret z
    ld [hl], 0
    ld a, $da
    call Beep
    call Point
    call Point
.safe
    or a
    ret
.hit
    scf
    ret
.past
    ; The left edge crosses this threshold exactly once per obstacle.
    add b
    cp PLAYER_X - 12
    jr c, .safe
    call Point
    ld hl, Passed
    inc [hl]
    ld a, [hl]
    cp 8
    jr z, .faster
    cp 24
    jr nz, .safe
.faster
    ld hl, Speed
    ld a, [hl]
    cp 4
    jr nc, .safe
    inc [hl]
    jr .safe

Point:
    ld hl, Score + 2
    ld b, 3
.next
    inc [hl]
    ld a, [hl]
    cp 10
    ret c
    ld [hl], 0
    dec hl
    dec b
    jr nz, .next
    ret

; One 2 by 2 object, flipped vertically for the ceiling.
Block:
    call Pair
    ld a, b
    add 8
    ld b, a
    bit 6, d
    jr z, Pair
    ld a, c
    sub 4
    ld c, a
Pair:
    call Sprite
    ld a, l
    add 8
    ld l, a
    call Sprite
    ld a, l
    sub 8
    ld l, a
    ret

; B = Y, L = X, C = tile, D = flags, E = next byte in Shadow.
Sprite:
    push hl
    ld h, HIGH(Shadow)
    ld a, l
    ld l, e
    ld [hl], b
    inc l
    ld [hli], a
    ld [hl], c
    inc l
    ld [hl], d
    inc l
    ld e, l
    inc c
    pop hl
    ret

Player:
    ld e, LOW(Shadow)
    ld a, [HeroY]
    ld b, a
    ld l, PLAYER_X
    ld d, 0
    ld c, 4
    ld a, [Goal]
    cp TOP
    jr nz, .draw
    ld d, $40
    ld c, 6
.draw
    call Block
    ld a, [HeroY]
    add 4
    ld b, a
    ld c, 13
    ld a, [Tick]
    and 3
    add PLAYER_X - 10
    ld l, a
    jp Sprite

Barrier:
    ld a, [hli]
    push af
    ld a, [hli]
    ld b, a
    ld a, [hl]
    and a
    ld a, b
    jr z, .hidden
    xor TOP ^ FLOOR_Y
    add 4
    jr .crystal
.hidden
    xor a
.crystal
    push af
    ld d, 0
    ld c, 8
    ld a, b
    cp TOP
    jr nz, .draw
    ld d, $40
    ld c, 10
.draw
    pop af
    ld h, a
    pop af
    ld l, a
    call Block
    ld b, h
    ld c, 12
    ld a, l
    add 4
    ld l, a
    jp Sprite

Ready:
    call WaitFrame
    call Random
    call ReadPad
    and 9
    jr z, Ready
    ret

Random:
    ld a, [Seed]
    sla a
    jr nc, .keep
    xor $1d
.keep
    ld [Seed], a
    ret

ReadPad:
    ld a, $10
    ldh [$ff00], a
    ldh a, [$ff00]
    ldh a, [$ff00]
    cpl
    and $0f
    ld b, a
    ld a, [Held]
    cpl
    and b
    ld [Pressed], a
    ld a, b
    ld [Held], a
    ld a, $30
    ldh [$ff00], a
    ld a, [Pressed]
    ret

Beep:
    ld b, a
    ld a, $bf
    ldh [$ff16], a
    ld a, $62
    ldh [$ff17], a
    ld a, b
    ldh [$ff18], a
    ld a, $86
    ldh [$ff19], a
    ret

Digits:
    ld b, 3
.next
    ld a, [hli]
    add $30
    ld [de], a
    inc de
    dec b
    jr nz, .next
    ret

Screen:
    xor a
    ldh [$ff40], a
    ld de, $9800
    ld bc, 1024
    call Copy
    ld hl, $fe00
    ld b, 160
    xor a
.clear
    ld [hli], a
    dec b
    jr nz, .clear
    ret

Light:
    ld a, $93
    ldh [$ff40], a
    ret

WaitFrame:
    ldh a, [$ff44]
    cp 144
    jr nc, WaitFrame
.wait
    ldh a, [$ff44]
    cp 144
    jr c, .wait
    ret

Copy:
    ld a, [hli]
    ld [de], a
    inc de
    dec bc
    ld a, b
    or c
    jr nz, Copy
    ret

Tiles: INCBIN "tiles"
Title: INCBIN "title"
Field: INCBIN "field"
Over: INCBIN "over"
