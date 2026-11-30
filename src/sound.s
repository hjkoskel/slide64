; slide64 SID sound (C64PORTPLAN.md §7), played from the race's raster
; interrupt once per PAL frame (fast.s calls sound_play).
;
;   voice 1: player 1 engine      pulse, pitch from _snd_engine[0]
;   voice 2: second engine        pulse, pitch from _snd_engine[1]
;   voice 3: effects              one at a time; a request replaces the
;                                 running effect if its priority is not lower
;
; An effect is a list of steps (control, frequency lo, frequency hi, frames),
; ended by a control byte of 0. The C side only writes _snd_engine and
; _snd_request (see sound.h).

        .export _snd_engine, _snd_request, sound_play, _sound_start, _sound_stop

fxp     = $fb                   ; zero-page pointer (free on the C64)

SID     = $d400

        .segment "BSS"
_snd_engine:    .res 4          ; two 16-bit SID frequencies, 0 = silent
_snd_request:   .res 1          ; effect id to start (0 = none)
cur_prio:       .res 1
fx_wait:        .res 1

        .segment "RODATA"
; id:           1 gun, 2 mine, 3 count, 4 go, 5 lap, 6 crash, 7 blast, 8 finish
prio:   .byte 0, 1, 2, 3, 3, 4, 5, 6, 5
fx_lo:  .byte 0, <fx_gun, <fx_mine, <fx_count, <fx_go, <fx_lap, <fx_crash, <fx_blast, <fx_finish
fx_hi:  .byte 0, >fx_gun, >fx_mine, >fx_count, >fx_go, >fx_lap, >fx_crash, >fx_blast, >fx_finish
fx_ad:  .byte 0, $00, $05, $00, $00, $00, $06, $0a, $00
fx_sr:  .byte 0, $00, $00, $a0, $a0, $a0, $00, $00, $a0

;               ctrl  lo   hi   frames
fx_gun:   .byte $81, $00, $38, 1,   $80, $00, $20, 2,   0
fx_mine:  .byte $11, $00, $06, 3,   $10, $00, $04, 4,   0
fx_count: .byte $11, $00, $1c, 8,   $10, $00, $1c, 4,   0
fx_go:    .byte $11, $00, $38, 16,  $10, $00, $38, 6,   0
fx_lap:   .byte $11, $00, $2c, 4,   $11, $00, $38, 6,   $10, $00, $38, 4,   0
fx_crash: .byte $81, $00, $0c, 2,   $80, $00, $08, 10,  0
fx_blast: .byte $81, $00, $18, 2,   $81, $00, $0c, 3,   $80, $00, $06, 30,  0
fx_finish:.byte $11, $00, $2c, 6,   $11, $00, $38, 6,   $11, $00, $44, 12,  $10, $00, $44, 6,   0

        .segment "CODE"

; void sound_start(void): volume up, both engine voices on (pulse)
_sound_start:
        ldx     #$18
        lda     #0
@clr:   sta     SID,x
        dex
        bpl     @clr
        lda     #$00
        sta     SID+2           ; pulse width $0800 (square)
        sta     SID+9
        lda     #$08
        sta     SID+3
        sta     SID+10
        lda     #$00
        sta     SID+5           ; voice 1: attack 0, decay 0
        sta     SID+12
        lda     #$a0
        sta     SID+6           ; voice 1: sustain 10, release 0
        lda     #$60
        sta     SID+13          ; voice 2 quieter
        lda     #$41            ; pulse + gate
        sta     SID+4
        sta     SID+11
        lda     #0
        sta     cur_prio
        sta     fx_wait
        sta     _snd_request
        sta     fxp
        sta     fxp+1
        lda     #$0f
        sta     SID+24          ; volume 15
        rts

; void sound_stop(void): silence
_sound_stop:
        lda     #0
        sta     SID+4
        sta     SID+11
        sta     SID+18
        sta     SID+24
        rts

sound_play:
        lda     _snd_engine     ; engines: just the pitch
        sta     SID+0
        lda     _snd_engine+1
        sta     SID+1
        lda     _snd_engine+2
        sta     SID+7
        lda     _snd_engine+3
        sta     SID+8

        ldx     _snd_request    ; new effect?
        beq     @run
        lda     #0
        sta     _snd_request
        lda     prio,x
        cmp     cur_prio
        bcc     @run            ; lower priority than the running one
        sta     cur_prio
        lda     fx_lo,x
        sta     fxp
        lda     fx_hi,x
        sta     fxp+1
        lda     fx_ad,x
        sta     SID+19
        lda     fx_sr,x
        sta     SID+20
        lda     #$08            ; test bit: restart the oscillator and envelope
        sta     SID+18
        lda     #0
        sta     fx_wait

@run:   lda     fxp+1
        beq     @done           ; no effect
        lda     fx_wait
        beq     @step
        dec     fx_wait
@done:  rts
@step:  ldy     #0
        lda     (fxp),y
        beq     @end
        sta     SID+18          ; control (waveform, gate)
        iny
        lda     (fxp),y
        sta     SID+14
        iny
        lda     (fxp),y
        sta     SID+15
        iny
        lda     (fxp),y
        sta     fx_wait
        clc
        lda     fxp
        adc     #4
        sta     fxp
        bcc     @rts
        inc     fxp+1
@rts:   rts
@end:   lda     #0
        sta     cur_prio
        sta     fxp+1           ; voice 3 keeps releasing with its gate off
        rts
