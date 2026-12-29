; ============================================================================
; Czesc kartridza: start, obraz, pad i przerwania. Wlaczana przez player.s.
; ----------------------------------------------------------------------------
; Obraz: u gory przewija sie rolka z nutami (tablica nazw 0, 64 klawisze po 4 piksele, polowka kafelka = 1/30 s), od linii
; 184 stoi klawiatura, tytul i wskazniki kanalow (tablica nazw 1). Muzyke i podzial ekranu odmierza licznik linii VRC6,
; ustawiany od nowa w kazdym wygaszaniu; takt muzyki przepuszcza inne przerwania, wiec podzial zawsze zdaza.
; ============================================================================
SPLIT_Y   = 184
KEYS_Y    = 187            ; duszki klawiszy (sprzet dodaje 1)
METER_ROW = $2400 + 27*32
TIME_POS  = $2400 + 26*32 + 21

T_METER   = 1              ; kafelki tablicy 1: 9 stopni wskaznika
T_DIGIT   = 10
T_KEY     = 24
T_CURSOR  = 25
T_CROSS   = 26

.code
.proc reset
        sei
        cld
        ldx #$FF
        txs
        inx
        stx $2000
        stx $2001
        stx $F001
        lda #$40
        sta $4017
        bit $2002
:       bit $2002
        bpl :-
        txa
:       sta $00,x
        sta $0200,x
        sta $0300,x
        inx
        bne :-
:       bit $2002
        bpl :-

        lda #$A0           ; RAM w $6000, pionowe odbicie, 8 bankow CHR po 1 KB
        sta $B003
        ldx #3
:       txa
        sta $D000,x
        clc
        adc #4
        sta $E000,x
        dex
        bpl :-

        lda FLAGS
        lsr
        bcc noScreen
        jsr loadScreen
noScreen:
        ldx #0
        lda #$F0
:       sta oam,x
        inx
        bne :-
        lda #45
        sta step
        jsr init
        lda #$88
        sta $2000
        cli

main:   lda frame
:       cmp frame
        beq :-
        lda FLAGS
        and #2
        beq :+
        jsr readPad
        jsr control
:       lda FLAGS
        lsr
        bcc main
        lda ready
        bne main           ; poprzedni obraz jeszcze czeka
        jsr draw
        inc ready
        jmp main
.endproc

.proc loadScreen
        lda #$3F
        sta $2006
        lda #0
        sta $2006
        tax
:       lda PALETTE,x
        sta $2007
        inx
        cpx #32
        bne :-
        lda #$20           ; tablica 0: pusta
        sta $2006
        lda #0
        sta $2006
        tax
        ldy #4
:       sta $2007
        inx
        bne :-
        dey
        bne :-
.repeat 4, i
:       lda SCREEN+i*256,x
        sta $2007
        inx
        bne :-
.endrepeat
:       lda SCREEN+27*32,x
        sta meters,x
        inx
        cpx #32
        bne :-
        rts
.endproc

; ----------------------------------------------------------------------------
.proc nmi
        pha
        txa
        pha
        tya
        pha
        lda FIRST_LATCH
        sta $F000
        lda #2
        sta $F001
        lda #0
        sta evIndex
        inc frame
        lda FLAGS
        lsr
        bcs :+
        jmp out
:       lda ready
        bne :+
        jmp position
:       lda #0
        sta $2003
        lda #>oam
        sta $4014
        lda rowReady
        beq noRow
        lda step           ; wiersz = step / 2, adres = $2000 + 32 * wiersz
        lsr
        jsr rowAddress
        ldx #0
:       lda line,x
        sta $2007
        lda line+1,x
        sta $2007
        lda line+2,x
        sta $2007
        lda line+3,x
        sta $2007
        inx
        inx
        inx
        inx
        cpx #32
        bne :-
        lda rowReady
        lsr
        beq rowDone
        lda step
        lsr
        clc
        adc #1
        cmp #30
        bne :+
        lda #0
:       jsr rowAddress
        lda #0
        ldx #8
:       sta $2007
        sta $2007
        sta $2007
        sta $2007
        dex
        bne :-
rowDone:
        lda #0
        sta rowReady
        beq status
noRow:  lda #>METER_ROW
        sta $2006
        lda #<METER_ROW
        sta $2006
        ldx #0
:       lda meters,x       ; razem z opisami: odczyt $2007 gubi sie, gdy trafi na pobieranie probki DPCM
        sta $2007
        lda meters+1,x
        sta $2007
        lda meters+2,x
        sta $2007
        lda meters+3,x
        sta $2007
        inx
        inx
        inx
        inx
        cpx #32
        bne :-
status: lda #>TIME_POS
        sta $2006
        lda #<TIME_POS
        sta $2006
        ldx #0
:       lda digits,x
        sta $2007
        inx
        cpx #5
        bne :-
        lda #0
        sta ready
position:
        lda #$88
        sta $2000
        lda #0
        sta $2005
        lda scroll
        sta $2005
        lda #$1E
        sta $2001
out:    pla
        tay
        pla
        tax
        pla
        rti
.endproc

.proc rowAddress           ; A = wiersz tablicy 0
        sta tmp
        lsr
        lsr
        lsr
        ora #$20
        sta $2006
        lda tmp
        asl
        asl
        asl
        asl
        asl
        sta $2006
        rts
.endproc

.proc irq
        pha
        txa
        pha
        tya
        pha
        ldx evIndex
        lda EV_LATCH,x
        sta $F000
        lda EV_CTRL,x
        sta $F001
        inc evIndex
        lda EV_SPLIT,x
        bne split
        lda busy
        beq :+
        inc pending
        bne out
:       inc busy
again:  cli
        jsr tick
        sei
        lda pending
        beq :+
        dec pending
        jmp again
:       sta busy
        beq out
split:  bit $2002
        lda #$99
        sta $2000
        lda #$04
        sta $2006
        lda #SPLIT_Y
        sta $2005
        lda #0
        sta $2005
        lda #(SPLIT_Y & $38) << 2
        sta $2006
out:    pla
        tay
        pla
        tax
        pla
        rti
.endproc

; ----------------------------------------------------------------------------
.proc readPad
        lda pad
        sta padOld
again:  jsr read
        sta tmp
        jsr read           ; DPCM potrafi przeklamac odczyt, wiec dwa razy to samo
        cmp tmp
        bne again
        sta pad
        lda padOld
        eor #$FF
        and pad
        sta padNew
        rts
read:   lda #1
        sta $4016
        lsr
        sta $4016
        ldx #8
:       lda $4016
        and #3
        cmp #1
        rol high
        dex
        bne :-
        lda high
        rts
.endproc

; A B Select Start Gora Dol Lewo Prawo
.proc control
        lda padNew
        and #$10
        beq notStart
        sei
        lda ended
        beq :+
        lda #0
        jsr startChapter
        jmp startDone
:       lda playing
        eor #1
        sta playing
        bne :+
        jsr silence
        jmp startDone
:       jsr restore
startDone:
        cli
notStart:
        lda padNew
        and #$01
        beq notRight
        ldx chapter
        inx
        cpx CHAPTERS
        bcs notRight
        txa
        jmp jump
notRight:
        lda padNew
        and #$02
        beq notLeft
        ldx chapter        ; na poczatku rozdzialu cofa do poprzedniego, dalej do poczatku tego
        beq go
        lda minutes
        cmp CH_MIN,x
        bne go
        lda seconds
        sec
        sbc CH_SEC,x
        cmp #2
        bcs go
        dex
go:     txa
jump:   sei
        jsr silenceAnd
        cli
        rts
notLeft:
        lda FLAGS          ; wybor kanalow ma sens tylko z obrazem
        lsr
        bcc done
        lda padNew
        and #$20
        beq :+
        inc cursor
        lda cursor
        and #7
        sta cursor
:       ldx cursor
        lda padNew
        bpl notMute
        lda bits,x
        eor muted
        jmp setMuted
notMute:
        asl
        bpl done
        lda bits,x         ; tylko ten kanal albo znowu wszystkie
        eor #$FF
        cmp muted
        bne setMuted
        lda #0
setMuted:
        sei
        sta muted
        bpl :+
        lda #$0F
        sta $4015
:       lda playing
        beq :+
        jsr restore
:       cli
done:   rts
bits:   .byte $01,$02,$04,$08,$80,$10,$20,$40   ; kolejnosc na ekranie
.endproc

.proc silenceAnd           ; cisza i rozdzial A
        pha
        jsr silence
        pla
        jmp startChapter
.endproc

.proc restore              ; po ciszy: wszystkie kanaly od nowa
        lda #$7F
        sta changed
        sta hiDirty
        jmp write
.endproc

; ----------------------------------------------------------------------------
; Przygotowuje bufory na nastepne wygaszanie.
.proc draw
        ldx #0             ; duszki od nowa
        lda #$F0
:       sta oam,x
        inx
        inx
        inx
        inx
        bne :-
        stx oamPos

        lda frame
        lsr
        bcs oddFrame
        ldx step
        inx
        cpx #60
        bne :+
        ldx #0
:       stx step
        txa                ; scroll = 4 * step + 58 (mod 240)
        asl
        asl
        clc
        adc #58
        bcs wrap
        cmp #240
        bcc :+
wrap:   sbc #240
:       sta scroll
        txa
        lsr
        lda #1
        bcs :+
        ldx #31            ; nowy wiersz kafelkow
        lda #0
clear:  sta line,x
        dex
        bpl clear
        lda #2
:       sta rowReady
        jmp voices
oddFrame:
        lda scroll
        clc
        adc #2
        cmp #240
        bcc :+
        sbc #240
:       sta scroll

voices: ldx #5
loop:   stx voice
        ldy offset,x
        lda muted
        and mask,x
        bne next
        lda shadow,y
        cpx #2
        beq triangle
        cpx #5
        beq sawtooth
        and #$0F
        bpl :+             ; zawsze
triangle:
        and #$80
        jmp :+
sawtooth:
        and #$3F
:       beq next
        lda shadow+1,y
        sta period
        lda shadow+2,y
        and highBits,x
        sta period+1
        jsr findNote
        sec
        sbc transpose,x
        sec
        sbc NOTE_BASE
        bcc next
        cmp #64
        bcs next
        sta column
        jsr keySprite
        lda frame
        lsr
        bcs next
        jsr plot
next:   ldx voice
        dex
        bpl loop
        jmp panel

offset:   .byte 0,3,6,11,14,17
mask:     .byte $01,$02,$04,$10,$20,$40
highBits: .byte 7,7,7,15,15,15
transpose:.byte 0,0,12,0,0,0
.endproc

.proc plot                 ; kolor glosu w wierszu rolki
        lda step
        lsr
        lda #0
        rol
        asl
        asl
        asl
        sta tmp            ; polowka * 8
        lda column
        and #1
        asl
        asl                ; strona * 4
        ora tmp
        ldx voice
        ora color,x
        tay
        lda column
        lsr
        tax
        lda clearTile,y
        and line,x
        ora paint,y
        sta line,x
        rts
color:  .byte 1,1,3,1,1,2
; [dolna polowka][prawa strona][kolor]
paint:     .byte 0,$01,$02,$03, 0,$04,$08,$0C, 0,$10,$20,$30, 0,$40,$80,$C0
clearTile: .byte $FC,$FC,$FC,$FC, $F3,$F3,$F3,$F3, $CF,$CF,$CF,$CF, $3F,$3F,$3F,$3F
.endproc

.proc keySprite            ; podswietla klawisz `column`
        ldy oamPos
        ldx voice
        lda #KEYS_Y
        sta oam,y
        clc
        adc #8
        sta oam+4,y
        lda #T_KEY
        sta oam+1,y
        sta oam+5,y
        lda palette,x
        sta oam+2,y
        sta oam+6,y
        lda column
        asl
        asl
        sta oam+3,y
        sta oam+7,y
        tya
        clc
        adc #8
        sta oamPos
        rts
palette: .byte 0,0,2,0,0,1
.endproc

; Klawisz o okresie `period` -> A (0 = C1). Glos 5 to pila, ktora ma inny dzielnik.
.proc findNote
        lda #0
        sta low
        lda #96
        sta high
loop:   lda low
        clc
        adc high
        lsr
        tay
        ldx voice
        cpx #5
        beq saw5
        lda PERIOD_LO,y
        cmp period
        lda PERIOD_HI,y
        sbc period+1
        jmp :+
saw5:   lda SAW_LO,y
        cmp period
        lda SAW_HI,y
        sbc period+1
:       bcc below          ; granica klawisza jest mniejsza niz okres: ten klawisz albo nizszy
        iny
        sty low
        bne check
below:  sty high
check:  lda low
        cmp high
        bcc loop
        rts
.endproc

; Wskazniki kanalow, wyciszenia i czas.
.proc panel
        lda p1
        ldx #0
        jsr meter
        lda p2
        ldx #1
        jsr meter
        lda tri
        asl
        lda #0
        bcc :+
        lda #15
:       ldx #2
        jsr meter
        lda noi
        ldx #3
        jsr meter
        lda $4015
        and #$10
        beq :+
        lda #15
:       ldx #4
        jsr meter
        lda v1
        ldx #5
        jsr meter
        lda v2
        ldx #6
        jsr meter
        lda saw
        and #$3F
        lsr
        cmp #16
        bcc :+
        lda #15
:       ldx #7
        jsr meter

        lda FLAGS
        and #2
        beq time
        ldy oamPos         ; kursor pod wybranym kanalem
        lda #METERS_Y-1
        sta oam,y
        lda #T_CURSOR
        sta oam+1,y
        lda #3
        sta oam+2,y
        lda cursor
        asl
        asl
        asl
        asl
        asl
        adc #4
        sta oam+3,y
time:   lda minutes
        ldx #0
        jsr number
        lda #T_DIGIT+10
        sta digits+2
        lda seconds
        ldx #3
        ; dalej: number
.endproc

.proc number               ; A na dwie cyfry w digits+X
        ldy #T_DIGIT-1
        sec
:       iny
        sbc #10
        bcs :-
        adc #T_DIGIT+10
        sta digits+1,x
        tya
        sta digits,x
        rts
.endproc
METERS_Y = 27*8

.proc meter                ; A = glosnosc 0..15, X = pozycja na ekranie
        and #$0F
        sta tmp
        lda muted
        and control::bits,x
        beq :+
        lda #0
        sta tmp
        ldy oamPos
        lda #METERS_Y-1
        sta oam,y
        lda #T_CROSS
        sta oam+1,y
        lda #3
        sta oam+2,y
        txa
        asl
        asl
        asl
        asl
        asl
        adc #4
        sta oam+3,y
        tya
        clc
        adc #4
        sta oamPos
:       lda playing
        bne :+
        sta tmp
:       txa
        asl
        asl
        tax
        lda tmp
        beq :+
        clc
        adc #1
:       cmp #8
        bcc small
        sbc #8
        clc
        adc #T_METER
        sta meters+3,x
        lda #T_METER+8
        sta meters+2,x
        rts
small:  adc #T_METER
        sta meters+2,x
        lda #T_METER
        sta meters+3,x
        rts
.endproc

.segment "VECTORS"
        .word nmi, reset, irq
