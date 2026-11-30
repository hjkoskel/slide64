; slide64 hot paths in 6502 assembly (ca65).
;
; smul: signed multiply, |mula| <= 255 (int), mulb signed char, result int.
;   Quarter squares: a*b = sq[a+b] - sq[|a-b|], sq[n] = floor(n*n/4).
;   About 60 cycles instead of ~440 for cc65's generic 16x16 multiply.
;
; Raster interrupt: counts PAL frames in _frame_count (the race runs a fixed
; number of steps per counted frame), plays the sound (sound.s), then hands
; over to the Kernal's register-restore exit. Installed only for the race, with the CIA (Kernal
; keyboard) interrupt switched off.

        .export _smul, _mula, _mulb, _mulfrac, _fr_v, _fr_k
        .export _irq_install, _irq_remove, _frame_count
        .import sound_play

        .segment "BSS"
_mula:  .res 2
_mulb:  .res 1
sign:   .res 1
ua:     .res 1
ub:     .res 1
p0:     .res 1
p1:     .res 1
_frame_count: .res 1
_fr_v:  .res 2
_fr_k:  .res 1
fr_neg: .res 1
fr_r0:  .res 1
fr_r1:  .res 1
old_irq: .res 2

        .segment "RODATA"
sqlo:
        .repeat 512, n
        .byte <((n * n) / 4)
        .endrep
sqhi:
        .repeat 512, n
        .byte >((n * n) / 4)
        .endrep

        .segment "CODE"

; int smul(void): returns mula * mulb in A (low) / X (high)
_smul:
        lda     #0
        sta     sign
        lda     _mula+1
        bpl     @apos
        lda     #0              ; |a| = -a (fits 8 bits)
        sec
        sbc     _mula
        sta     ua
        lda     #$80
        sta     sign
        jmp     @bchk
@apos:  lda     _mula
        sta     ua
@bchk:  lda     _mulb
        bpl     @bpos
        eor     #$ff
        clc
        adc     #1
        tay
        lda     sign
        eor     #$80
        sta     sign
        tya
@bpos:  sta     ub
        clc
        lda     ua
        adc     ub
        tax                     ; low byte of a+b
        bcs     @sumhi
        lda     sqlo,x
        sta     p0
        lda     sqhi,x
        sta     p1
        jmp     @diff
@sumhi: lda     sqlo+256,x
        sta     p0
        lda     sqhi+256,x
        sta     p1
@diff:  lda     ua
        sec
        sbc     ub
        bcs     @dpos
        eor     #$ff            ; carry is clear: +1 gives -(a-b)
        adc     #1
@dpos:  tay
        lda     p0
        sec
        sbc     sqlo,y
        sta     p0
        lda     p1
        sbc     sqhi,y
        tax
        lda     p0
        bit     sign
        bpl     @done
        eor     #$ff            ; negate X:A
        clc
        adc     #1
        pha
        txa
        eor     #$ff
        adc     #0
        tax
        pla
@done:  rts

; int mulfrac(void): (fr_v * fr_k) >> 8, fr_v signed 16-bit, fr_k 0..255.
; u = |v| = hi*256 + lo  ->  u*k >> 8 = hi*k + (lo*k >> 8), each 8x8
; product from the quarter-square tables (a+b <= 510). About 110 cycles.
_mulfrac:
        lda     #0
        sta     fr_neg
        lda     _fr_v+1
        bpl     @pos
        lda     #0              ; |v|
        sec
        sbc     _fr_v
        sta     _fr_v
        lda     #0
        sbc     _fr_v+1
        sta     _fr_v+1
        inc     fr_neg
@pos:   ; lo * k: keep the high byte only
        lda     _fr_v
        clc
        adc     _fr_k
        tax
        bcs     @l_hi
        lda     sqhi,x
        sta     fr_r0           ; sq[lo+k] high byte (low byte only matters for borrow)
        lda     sqlo,x
        jmp     @l_dif
@l_hi:  lda     sqhi+256,x
        sta     fr_r0
        lda     sqlo+256,x
@l_dif: pha
        lda     _fr_v
        sec
        sbc     _fr_k
        bcs     @l_p
        eor     #$ff
        adc     #1
@l_p:   tay
        pla
        sec
        sbc     sqlo,y
        lda     fr_r0
        sbc     sqhi,y
        sta     fr_r0           ; (lo*k) >> 8
        ; hi * k (hi <= 127): full 16-bit product
        lda     _fr_v+1
        clc
        adc     _fr_k
        tax
        bcs     @h_hi
        lda     sqlo,x
        sta     fr_r1
        lda     sqhi,x
        jmp     @h_dif
@h_hi:  lda     sqlo+256,x
        sta     fr_r1
        lda     sqhi+256,x
@h_dif: pha
        lda     _fr_v+1
        sec
        sbc     _fr_k
        bcs     @h_p
        eor     #$ff
        adc     #1
@h_p:   tay
        lda     fr_r1
        sec
        sbc     sqlo,y
        sta     fr_r1
        pla
        sbc     sqhi,y
        tax                     ; X:fr_r1 = hi*k
        lda     fr_r1
        clc
        adc     fr_r0
        bcc     @nc
        inx
@nc:    ldy     fr_neg
        beq     @done
        eor     #$ff            ; negate X:A
        clc
        adc     #1
        pha
        txa
        eor     #$ff
        adc     #0
        tax
        pla
@done:  rts

; void irq_install(void): raster IRQ at line 250 (bottom border area)
_irq_install:
        sei
        lda     #$7f
        sta     $dc0d           ; CIA 1 interrupts off (Kernal keyboard scan)
        lda     $dc0d           ; acknowledge any pending one
        lda     $0314
        sta     old_irq
        lda     $0315
        sta     old_irq+1
        lda     #<raster
        sta     $0314
        lda     #>raster
        sta     $0315
        lda     #250
        sta     $d012
        lda     $d011
        and     #$7f            ; line < 256
        sta     $d011
        lda     #$01
        sta     $d01a           ; raster interrupt on
        sta     $d019           ; acknowledge
        cli
        rts

; void irq_remove(void): back to the Kernal's CIA interrupt
_irq_remove:
        sei
        lda     #$00
        sta     $d01a
        lda     #$ff
        sta     $d019
        lda     old_irq
        sta     $0314
        lda     old_irq+1
        sta     $0315
        lda     #$81
        sta     $dc0d           ; CIA 1 timer A interrupt back on
        cli
        rts

raster:
        lda     #$01
        sta     $d019           ; acknowledge
        inc     _frame_count
        jsr     sound_play      ; SID player (sound.s), once per frame
        jmp     $ea81           ; Kernal: restore A/X/Y and RTI
