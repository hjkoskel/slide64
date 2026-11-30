; slide64: the car step (car.c car_update_c) in 6502 assembly.
;
; It must give exactly the results of the C reference, including its
; integer rounding: mulfrac truncates toward zero, cc65's >> on negative
; ints rounds down (arithmetic shift), unsigned sums wrap at 16 bits. The
; CU_DIFFTEST build runs both on every call and compares all outputs.
;
; Call: cu_i = car, cu_joy = joystick bits, then jsr _car_update_asm.
; Returns 1 in A when a lap was completed. Uses zero page $40-$7F as scratch
; (BASIC's area; BASIC does not run and the Kernal interrupt is off during a
; race) and $FD/$FE as a pointer.

        .export _car_update_asm, _cu_i, _cu_joy
        .import _car_x, _car_y, _car_vx, _car_vy, _car_sfix, _car_dir16, _car_speed
        .import _car_heading, _car_layer, _car_next_cp, _car_lap, _car_flags
        .import _car_sprite_x, _car_sprite_y, _car_damage
        .import _car_dir_x, _car_dir_y, _car_drive_limit, _car_steer_step, _car_surface_keep
        .import _track_map, _track_info0, _track_info1, _track_checkpoint_count
        .import _cp_hx1, _cp_hx2, _cp_y1, _cp_y2
        .import _mulfrac, _fr_v, _fr_k, _smul, _mula, _mulb
        .import _sound_listeners, _snd_request

; joystick and flag bits (hw.h, car.h, track.h)
PAD_UP = 1
PAD_DOWN = 2
PAD_LEFT = 4
PAD_RIGHT = 8
F_HIDDEN = $02
F_BUMPED = $04
F_X8 = $08
F_DRIVE = $10
F_OIL = $20
F_OIL_LEFT = $40
WALL = $80
TOGROUND = $40
FINISH = $20
TODECK = $40
HIDDEN = $20
K_DRIVE = 240
K_COAST = 227
K_BRAKE = 224
K_SFIX_COAST = 227
THROTTLE = 582
REVERSE = $f31c                 ; -3300
WALL_KEEP = 160
SFX_CRASH = 6

; zero-page scratch
ci      = $40
ci2     = $41
joy     = $42
vx      = $43
vy      = $45
sfix    = $47
sfix0   = $49
px      = $4b                   ; x (1/64 px)
py16    = $4d                   ; y
nx      = $4f
ny      = $51
mx      = $53
my      = $55
limit   = $57
dir     = $59
flags   = $5b
layer   = $5c
lapdone = $5d
half    = $5e
keep    = $5f
cls     = $60
active  = $61
tmp     = $62
fx      = $64
fy      = $66
bx      = $68
by      = $69
i0      = $6a
i1      = $6b
hx      = $6c
pyb     = $6d                   ; y in pixels (byte)
atx     = $6e
aty     = $70
at_pair = $72
step8   = $73
tmp2    = $74
sector  = $75
ptr     = $fd

        .segment "BSS"
_cu_i:  .res 1
_cu_joy: .res 1

        .segment "RODATA"
rowlo:  .repeat 48, r
        .byte <(_track_map + r * 80)
        .endrep
rowhi:  .repeat 48, r
        .byte >(_track_map + r * 80)
        .endrep
bitmask: .byte 1, 2, 4, 8

        .segment "CODE"

; ---- helpers --------------------------------------------------------------

; info byte at (atx, aty) for `layer`; outside the track = WALL.
; Sets at_pair when inside. Returns A (N = wall bit).
info_at:
        lda     atx+1
        cmp     #$50            ; x >= 20480
        bcs     @out
        lda     aty+1
        cmp     #$2f            ; y >= 12160 ($2f80)
        bcc     @in
        bne     @out
        lda     aty
        cmp     #$80
        bcs     @out
@in:    ldx     aty+1
        lda     rowlo,x
        sta     ptr
        lda     rowhi,x
        sta     ptr+1
        ldy     atx+1
        lda     (ptr),y
        sta     at_pair
        tax
        lda     layer
        bne     @l1
        lda     _track_info0,x
        rts
@l1:    lda     _track_info1,x
        rts
@out:   lda     #WALL
        rts

; (A/X * Y) >> 8, truncated toward zero -> A/X
frac:   sta     _fr_v
        stx     _fr_v+1
        sty     _fr_k
        jmp     _mulfrac

; negate A/X
neg:    eor     #$ff
        clc
        adc     #1
        pha
        txa
        eor     #$ff
        adc     #0
        tax
        pla
        rts

; ---- the step ---------------------------------------------------------------

_car_update_asm:
        lda     _cu_i
        sta     ci
        asl     a
        sta     ci2
        lda     _cu_joy
        sta     joy
        ldx     ci2
        lda     _car_vx,x
        sta     vx
        lda     _car_vx+1,x
        sta     vx+1
        lda     _car_vy,x
        sta     vy
        lda     _car_vy+1,x
        sta     vy+1
        lda     _car_sfix,x
        sta     sfix
        sta     sfix0
        lda     _car_sfix+1,x
        sta     sfix+1
        sta     sfix0+1
        lda     _car_x,x
        sta     px
        sta     atx
        lda     _car_x+1,x
        sta     px+1
        sta     atx+1
        lda     _car_y,x
        sta     py16
        sta     aty
        lda     _car_y+1,x
        sta     py16+1
        sta     aty+1
        lda     _car_dir16,x
        sta     dir
        lda     _car_dir16+1,x
        sta     dir+1
        ldy     ci
        lda     _car_flags,y
        sta     flags
        lda     _car_layer,y
        sta     layer
        lda     #0
        sta     lapdone

        ; surface class of the car's cell
        jsr     info_at
        and     #$0f
        sta     cls

        ; drive limit, lowered by damage: 1/8 per 256 points, at most 4 steps
        asl     a
        tay
        lda     _car_drive_limit,y
        sta     limit
        lda     _car_drive_limit+1,y
        sta     limit+1
        sta     tmp+1           ; step8 = limit >> 3 (positive)
        lda     _car_drive_limit,y
        lsr     tmp+1
        ror     a
        lsr     tmp+1
        ror     a
        lsr     tmp+1
        ror     a
        sta     step8
        lda     tmp+1
        sta     tmp2
        ldx     ci2
        lda     _car_damage+1,x
        cmp     #5
        bcc     @lv
        lda     #4
@lv:    tax
        beq     @lvdone
@lvlp:  lda     limit
        sec
        sbc     step8
        sta     limit
        lda     limit+1
        sbc     tmp2
        sta     limit+1
        dex
        bne     @lvlp
@lvdone:

        ; throttle, brake, coast
        lda     joy
        and     #(PAD_UP | PAD_DOWN)
        sta     active
        lda     #K_DRIVE
        sta     keep
        lda     joy
        and     #PAD_UP
        beq     @nothr
        lda     sfix
        clc
        adc     #<THROTTLE
        sta     sfix
        lda     sfix+1
        adc     #>THROTTLE
        sta     sfix+1
        ; if (sfix > limit) sfix = limit   (signed: limit - sfix < 0)
        lda     limit
        cmp     sfix
        lda     limit+1
        sbc     sfix+1
        bvc     @nv1
        eor     #$80
@nv1:   bpl     @noclamp
        lda     limit
        sta     sfix
        lda     limit+1
        sta     sfix+1
@noclamp:
        lda     flags
        ora     #F_DRIVE
        sta     flags
@nothr: lda     joy
        and     #PAD_DOWN
        beq     @nobrake
        lda     flags
        and     #F_DRIVE
        beq     @reverse
        lda     #K_BRAKE
        sta     keep
        lda     #0
        sta     sfix
        sta     sfix+1
        ldx     ci2             ; car_speed < 100: drive latch off
        lda     _car_speed+1,x
        bne     @nobrake
        lda     _car_speed,x
        cmp     #100
        bcs     @nobrake
        lda     flags
        and     #<~F_DRIVE
        sta     flags
        jmp     @nobrake
@reverse:
        lda     #<REVERSE
        sta     sfix
        lda     #>REVERSE
        sta     sfix+1
@nobrake:
        lda     active
        bne     @isactive
        lda     sfix
        ldx     sfix+1
        ldy     #K_SFIX_COAST
        jsr     frac
        sta     sfix
        stx     sfix+1
        lda     #K_COAST
        sta     keep
@isactive:

        ; steering
        lda     cls
        asl     a
        tay
        lda     joy
        and     #PAD_LEFT
        beq     @noleft
        lda     dir
        sec
        sbc     _car_steer_step,y
        sta     dir
        lda     dir+1
        sbc     _car_steer_step+1,y
        sta     dir+1
@noleft:
        lda     joy
        and     #PAD_RIGHT
        beq     @noright
        lda     dir
        clc
        adc     _car_steer_step,y
        sta     dir
        lda     dir+1
        adc     _car_steer_step+1,y
        sta     dir+1
@noright:

        ; oil: spin with speed, one way per entry
        lda     cls
        cmp     #10
        bne     @notoil
        ldx     ci2
        lda     flags
        and     #F_OIL
        bne     @oilon
        lda     flags
        ora     #F_OIL
        sta     flags
        lda     _car_speed,x
        and     #1
        beq     @oileven
        lda     flags
        ora     #F_OIL_LEFT
        sta     flags
        jmp     @oilon
@oileven:
        lda     flags
        and     #<~F_OIL_LEFT
        sta     flags
@oilon: lda     _car_speed+1,x  ; tmp = speed + (speed >> 2)
        sta     tmp+1
        lda     _car_speed,x
        lsr     tmp+1
        ror     a
        lsr     tmp+1
        ror     a
        clc
        adc     _car_speed,x
        sta     tmp
        lda     tmp+1
        adc     _car_speed+1,x
        sta     tmp+1
        lda     flags
        and     #F_OIL_LEFT
        beq     @oilright
        lda     dir
        sec
        sbc     tmp
        sta     dir
        lda     dir+1
        sbc     tmp+1
        sta     dir+1
        jmp     @oildone
@oilright:
        lda     dir
        clc
        adc     tmp
        sta     dir
        lda     dir+1
        adc     tmp+1
        sta     dir+1
        jmp     @oildone
@notoil:
        lda     flags
        and     #<~F_OIL
        sta     flags
@oildone:

        ; velocity decay (surface drag folded in)
        ldy     cls
        lda     _car_surface_keep,y
        beq     @nod
        tay
        lda     keep
        ldx     #0
        jsr     frac
        sta     keep
@nod:   lda     vx
        ldx     vx+1
        ldy     keep
        jsr     frac
        sta     vx
        stx     vx+1
        lda     vy
        ldx     vy+1
        ldy     keep
        jsr     frac
        sta     vy
        stx     vy+1

        ; force: mean drive along one of 16 directions
        lda     sfix
        ora     sfix+1
        ora     sfix0
        ora     sfix0+1
        bne     @force
        jmp     @noforce
@force: ; s = ((sfix >> 1) + (sfix0 >> 1)) >> 6   (arithmetic shifts)
        lda     sfix+1
        cmp     #$80
        ror     a
        sta     tmp+1
        lda     sfix
        ror     a
        sta     tmp
        lda     sfix0+1
        cmp     #$80
        ror     a
        sta     tmp2
        lda     sfix0
        ror     a
        clc
        adc     tmp
        sta     tmp
        lda     tmp2
        adc     tmp+1
        ldx     #6
@sh6:   cmp     #$80
        ror     a
        ror     tmp
        dex
        bne     @sh6
        sta     _mula+1
        lda     tmp
        sta     _mula
        ; sector = (dir >> 12) & 15
        lda     dir+1
        lsr     a
        lsr     a
        lsr     a
        lsr     a
        tax
        stx     sector
        lda     _car_dir_x,x
        sta     _mulb
        jsr     _smul           ; fx = smul() >> 5
        jsr     asr5
        sta     fx
        stx     fx+1
        ldx     sector
        lda     _car_dir_y,x
        sta     _mulb
        jsr     _smul
        jsr     asr5
        sta     fy
        stx     fy+1
        ldy     #94             ; x 47/128 under drive
        lda     active
        bne     @kf
        ldy     #156            ; x 39/64 coasting
@kf:    sty     tmp2
        lda     fx
        ldx     fx+1
        jsr     frac
        clc
        adc     vx
        sta     vx
        txa
        adc     vx+1
        sta     vx+1
        lda     fy
        ldx     fy+1
        ldy     tmp2
        jsr     frac
        clc
        adc     vy
        sta     vy
        txa
        adc     vy+1
        sta     vy+1
@noforce:

        ; ice push: v += v >> 5
        lda     cls
        cmp     #5
        bne     @noice
        lda     vx
        ldx     vx+1
        jsr     asr5
        clc
        adc     vx
        sta     vx
        txa
        adc     vx+1
        sta     vx+1
        lda     vy
        ldx     vy+1
        jsr     asr5
        clc
        adc     vy
        sta     vy
        txa
        adc     vy+1
        sta     vy+1
@noice:
        ; bump: halve once per entry
        lda     cls
        cmp     #11
        bne     @nobump
        lda     flags
        and     #F_BUMPED
        bne     @bumpdone
        lda     vx+1
        cmp     #$80
        ror     vx+1
        ror     vx
        lda     vy+1
        cmp     #$80
        ror     vy+1
        ror     vy
        lda     flags
        ora     #F_BUMPED
        sta     flags
        jmp     @bumpdone
@nobump:
        lda     flags
        and     #<~F_BUMPED
        sta     flags
@bumpdone:

        ; movement per half step: v * 15 / 256
        lda     vx
        ldx     vx+1
        ldy     #15
        jsr     frac
        sta     mx
        stx     mx+1
        lda     vy
        ldx     vy+1
        ldy     #15
        jsr     frac
        sta     my
        stx     my+1

        lda     #2
        sta     half
@half:  lda     px
        clc
        adc     mx
        sta     nx
        sta     atx
        lda     px+1
        adc     mx+1
        sta     nx+1
        sta     atx+1
        lda     py16
        clc
        adc     my
        sta     ny
        sta     aty
        lda     py16+1
        adc     my+1
        sta     ny+1
        sta     aty+1
        jsr     info_at
        bmi     @wall
        lda     nx              ; free: move (at_pair is this cell)
        sta     px
        lda     nx+1
        sta     px+1
        lda     ny
        sta     py16
        lda     ny+1
        sta     py16+1
        jmp     @moved
@wall:  lda     nx              ; bx = wall at (nx, y)
        sta     atx
        lda     nx+1
        sta     atx+1
        lda     py16
        sta     aty
        lda     py16+1
        sta     aty+1
        jsr     info_at
        and     #WALL
        sta     bx
        lda     px              ; by = wall at (x, ny)
        sta     atx
        lda     px+1
        sta     atx+1
        lda     ny
        sta     aty
        lda     ny+1
        sta     aty+1
        jsr     info_at
        and     #WALL
        sta     by
        ; crash sound when |vx| > 300 or |vy| > 300, for listening cars
        lda     vx
        ldx     vx+1
        jsr     over300
        bcs     @snd
        lda     vy
        ldx     vy+1
        jsr     over300
        bcc     @nosnd
@snd:   ldx     ci
        lda     bitmask,x
        and     _sound_listeners
        beq     @nosnd
        lda     #SFX_CRASH
        sta     _snd_request
@nosnd: lda     bx
        beq     @tryby
        lda     by
        bne     @both
        ; blocked in x only: vx reverses, vy keeps, slide along y
        jsr     vx_reflect
        jsr     vy_keep
        lda     ny
        sta     py16
        lda     ny+1
        sta     py16+1
        jmp     @hitdone
@tryby: lda     by
        beq     @both
        ; blocked in y only
        jsr     vy_reflect
        jsr     vx_keep
        lda     nx
        sta     px
        lda     nx+1
        sta     px+1
        jmp     @hitdone
@both:  jsr     vx_reflect
        jsr     vy_reflect
@hitdone:
        lda     #0
        sta     mx
        sta     mx+1
        sta     my
        sta     my+1
        lda     px              ; at_pair = the car's (possibly unchanged) cell
        sta     atx
        lda     px+1
        sta     atx+1
        lda     py16
        sta     aty
        lda     py16+1
        sta     aty+1
        jsr     info_at
@moved:
        ; position as bytes: hx = x / 2 px, pyb = y px
        lda     px
        asl     a
        lda     px+1
        rol     a
        sta     hx
        lda     py16+1
        sta     tmp
        lda     py16
        asl     a
        rol     tmp
        asl     a
        rol     tmp
        lda     tmp
        sta     pyb
        ldx     at_pair
        lda     _track_info0,x
        sta     i0
        lda     _track_info1,x
        sta     i1
        ; layers
        lda     layer
        bne     @onground
        lda     i0
        and     #TOGROUND
        beq     @laydone
        lda     #1
        sta     layer
        jmp     @laydone
@onground:
        lda     i1
        and     #TODECK
        beq     @laydone
        lda     #0
        sta     layer
@laydone:
        ; laps
        ldy     ci
        lda     _car_next_cp,y
        cmp     _track_checkpoint_count
        bcs     @finish
        tax
        lda     hx
        cmp     _cp_hx1,x
        bcc     @cpdone
        lda     _cp_hx2,x
        cmp     hx
        bcc     @cpdone
        lda     pyb
        cmp     _cp_y1,x
        bcc     @cpdone
        lda     _cp_y2,x
        cmp     pyb
        bcc     @cpdone
        inx
        txa
        sta     _car_next_cp,y
        jmp     @cpdone
@finish:
        lda     i0
        and     #FINISH
        bne     @lap
        lda     layer
        beq     @fl0
        lda     i1
        jmp     @fl
@fl0:   lda     i0
@fl:    and     #$0f
        cmp     #9
        bne     @cpdone
@lap:   lda     #0
        sta     _car_next_cp,y
        lda     _car_lap,y
        clc
        adc     #1
        sta     _car_lap,y
        lda     #1
        sta     lapdone
@cpdone:
        ; hidden under a deck
        lda     layer
        beq     @nohide
        lda     i1
        and     #HIDDEN
        beq     @nohide
        lda     flags
        ora     #F_HIDDEN
        sta     flags
        jmp     @hidedone
@nohide:
        lda     flags
        and     #<~F_HIDDEN
        sta     flags
@hidedone:
        dec     half
        beq     @halfdone
        jmp     @half
@halfdone:

        ; sprite position: x = (x >> 6) + 13, y = pyb + 40
        lda     px+1
        sta     tmp+1
        lda     px
        ldx     #6
@sx:    lsr     tmp+1
        ror     a
        dex
        bne     @sx
        clc
        adc     #13
        ldy     ci
        sta     _car_sprite_x,y
        lda     tmp+1
        adc     #0
        and     #1
        beq     @x8off
        lda     flags
        ora     #F_X8
        sta     flags
        jmp     @x8done
@x8off: lda     flags
        and     #<~F_X8
        sta     flags
@x8done:
        lda     pyb
        clc
        adc     #40
        sta     _car_sprite_y,y

        ; measured speed = (|vx| + |vy|) >> 1, 16-bit wrap
        lda     vx
        ldx     vx+1
        bpl     @ax
        jsr     neg
@ax:    sta     tmp
        stx     tmp+1
        lda     vy
        ldx     vy+1
        bpl     @ay
        jsr     neg
@ay:    clc
        adc     tmp
        sta     tmp
        txa
        adc     tmp+1
        lsr     a
        ror     tmp
        ldx     ci2
        sta     _car_speed+1,x
        lda     tmp
        sta     _car_speed,x

        ; store the state
        lda     px
        sta     _car_x,x
        lda     px+1
        sta     _car_x+1,x
        lda     py16
        sta     _car_y,x
        lda     py16+1
        sta     _car_y+1,x
        lda     vx
        sta     _car_vx,x
        lda     vx+1
        sta     _car_vx+1,x
        lda     vy
        sta     _car_vy,x
        lda     vy+1
        sta     _car_vy+1,x
        lda     sfix
        sta     _car_sfix,x
        lda     sfix+1
        sta     _car_sfix+1,x
        lda     dir
        sta     _car_dir16,x
        lda     dir+1
        sta     _car_dir16+1,x
        ldy     ci
        sta     _car_heading,y
        lda     flags
        sta     _car_flags,y
        lda     layer
        sta     _car_layer,y
        lda     lapdone
        ldx     #0
        rts

; A/X arithmetic shift right by 5
asr5:   stx     tmp2
        ldy     #5
@l:     pha
        lda     tmp2
        cmp     #$80
        ror     tmp2
        pla
        ror     a
        dey
        bne     @l
        ldx     tmp2
        rts

; carry set when |A/X| > 300
over300:
        cpx     #$80
        bcc     @p
        jsr     neg
@p:     cpx     #1
        bcc     @no             ; < 256
        bne     @yes            ; >= 512 (also 32768)
        cmp     #$2d            ; 256 + 45 = 301
        rts                     ; carry = A >= $2d
@yes:   sec
        rts
@no:    clc
        rts

; wall response: reflect = -(v * 10/16), keep = v * 10/16
vx_reflect:
        lda     vx
        ldx     vx+1
        ldy     #WALL_KEEP
        jsr     frac
        jsr     neg
        sta     vx
        stx     vx+1
        rts
vx_keep:
        lda     vx
        ldx     vx+1
        ldy     #WALL_KEEP
        jsr     frac
        sta     vx
        stx     vx+1
        rts
vy_reflect:
        lda     vy
        ldx     vy+1
        ldy     #WALL_KEEP
        jsr     frac
        jsr     neg
        sta     vy
        stx     vy+1
        rts
vy_keep:
        lda     vy
        ldx     vy+1
        ldy     #WALL_KEEP
        jsr     frac
        sta     vy
        stx     vy+1
        rts
