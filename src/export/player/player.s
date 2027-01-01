; ============================================================================
; Odtwarzacz utworow na 2A03 + VRC6. Z jednego zrodla powstaja dwie wersje: NSF (-D NSF=1) i kartridz z mapperem 24.
; Skladanie: tools/py/gen_player.py -> src/export/PlayerCode.h. Dane w $8000-$EFFF sklada Cartridge.h.
; ----------------------------------------------------------------------------
; $6000-$7FFF  RAM: okno dekompresora
; $8000-$BFFF  strumien utworu (bank 16 KB)
; $C000-$DFFF  probki DPCM (bank 8 KB)
; $E000-$EFFF  tablice, $F000-$FFFF ten kod
; ----------------------------------------------------------------------------
; Strumien: na kazdy takt bajt maski zmienionych kanalow i ich dane (`decode`). Maska 0: bajt n = n taktow bez zmian,
; n = 0 konczy rozdzial. Kompresja: 0..127 = tyle+1 bajtow doslownie; 128+n = n+4 bajtow spod adresu w oknie (dwa bajty).
; ============================================================================
.setcpu "6502"

; --- tablice skladane przez eksporter ---
FLAGS       = $E000        ; 1 = wizualizacja, 2 = pad, 4 = zapetlenie
CHAPTERS    = $E001        ; liczba rozdzialow
RATE        = $E002        ; takty na sekunde (2 bajty)
FIRST_LATCH = $E004        ; od NMI do pierwszego przerwania
NOTE_BASE   = $E005        ; najnizszy klawisz na ekranie, liczony od C1
LOOP        = $E006        ; rozdzial, do ktorego wraca petla
SMP_BANK    = $E100        ; tablice probek po 128
SMP_ADDR    = $E180
SMP_LEN     = $E200
SMP_RATE    = $E280
CH_BANK     = $E300        ; tablice rozdzialow po 64
CH_LO       = $E340
CH_HI       = $E380
CH_MIN      = $E3C0
CH_SEC      = $E400
EV_LATCH    = $E440        ; do nastepnego przerwania
EV_CTRL     = $E450        ; 3 = wlacz nastepne, 0 = ostatnie w klatce
EV_SPLIT    = $E460        ; 1 = podzial ekranu, 0 = takt muzyki
PERIOD_LO   = $E500        ; okresy 96 klawiszy: pulse, potem pila
PERIOD_HI   = $E560
SAW_LO      = $E5C0
SAW_HI      = $E620
SMP_LEVEL   = $E680        ; poziom licznika na poczatku probki
PALETTE     = $E700
SCREEN      = $E800        ; nieruchoma czesc ekranu, 1 KB

RING        = $60          ; starszy bajt adresu okna
CHANNELS    = 8

.zeropage
count:    .res 1           ; ile bajtow zostalo w biezacym kawalku
match:    .res 1           ; bit 7: kopia z okna
src:      .res 2
bank:     .res 1
copy:     .res 2
dst:      .res 2
idle:     .res 1           ; takty bez zmian
changed:  .res 1
hiDirty:  .res 1           ; ktore pulse 2A03 maja nowy starszy bajt okresu
playing:  .res 1           ; 0 = pauza albo koniec
ended:    .res 1
dmcEvent: .res 1
muted:    .res 1           ; maska kanalow
clock:    .res 2           ; takty w biezacej sekundzie
minutes:  .res 1
seconds:  .res 1
chapter:  .res 1
shadow:   .res 20          ; stan kanalow: patrz nizej
p1 = shadow
p2 = shadow+3
tri = shadow+6
noi = shadow+9
v1 = shadow+11
v2 = shadow+14
saw = shadow+17

.ifndef NSF
busy:     .res 1           ; takt muzyki w toku
pending:  .res 1           ; takty, ktore nadeszly w tym czasie
evIndex:  .res 1
frame:    .res 1
ready:    .res 1           ; 1 = bufory czekaja na wygaszanie
pad:      .res 1
padOld:   .res 1
padNew:   .res 1
cursor:   .res 1
scroll:   .res 1           ; 0..239
step:     .res 1           ; 0..59: wiersz rolki w polowkach kafelka
rowReady: .res 1           ; 1 = wiersz do wpisania, 2 = takze pusty pod nim
tmp:      .res 1
low:      .res 1
high:     .res 1
voice:    .res 1
column:   .res 1
oamPos:   .res 1
period:   .res 2
.endif

.ifndef NSF
.segment "OAM"
oam:      .res 256
.bss
line:     .res 32          ; kafelki wiersza rolki
meters:   .res 32          ; wiersz ekranu: opisy i wskazniki kanalow
digits:   .res 5
.endif

.code
; Stale adresy wejscia
        jmp init           ; $F000
        jmp tick           ; $F003

; ----------------------------------------------------------------------------
; Bajt strumienia bez kompresji -> A. Niszczy Y.
.proc fetch
        ldy #0
        lda (src),y
        inc src
        bne done
        inc src+1
        ldy src+1
        cpy #$C0
        bne done
        ldy #$80
        sty src+1
        inc bank
        pha
        lda bank
        jsr setBank
        pla
done:   rts
.endproc

.proc setBank              ; bank 16 KB z A
.ifdef NSF
        asl
        asl
        sta $5FF8
        ora #1
        sta $5FF9
        eor #3
        sta $5FFA
        ora #1
        sta $5FFB
.else
        sta $8000
.endif
        rts
.endproc

; Nastepny bajt po dekompresji -> A. Niszczy X, Y.
.proc get
        lda count
        bne have
        jsr fetch
        tax
        bmi isMatch
        inx
        stx count
        lda #0
        sta match
        beq have
isMatch:
        txa
        sec
        sbc #$80-4
        sta count
        lda #$80
        sta match
        jsr fetch
        sta copy
        jsr fetch
        sta copy+1
have:   dec count
        bit match
        bmi fromRing
        jsr fetch
        jmp store
fromRing:
        ldy #0
        lda (copy),y
        inc copy
        bne store
        inc copy+1
        bpl store
        ldy #RING
        sty copy+1
store:  ldy #0
        sta (dst),y
        inc dst
        bne done
        inc dst+1
        bpl done
        ldy #RING
        sty dst+1
done:   rts
.endproc

; ----------------------------------------------------------------------------
.proc init
        lda #$0F
        sta $4015
        lda #$C0           ; bez przerwan licznika ramek
        sta $4017
        lda #$08           ; pulse: bez przestrajania sprzetowego
        sta $4001
        sta $4005
        lda #$FF           ; trojkat stoi po wlaczeniu na szczycie i przycisza szum i DPCM (mikser jest nieliniowy);
        sta $4008          ; 15 krokow po 2048 cykli sprowadza go do zera, jak w silniku
        sta $400A
        sta $400B
        lda #$C0
        sta $4017
        ldx #25            ; 15,7 kroku; krok 16 to tez zero
        ldy #0
:       dey
        bne :-
        dex
        bne :-
        stx $4008
        sta $4017
        lda #0
        sta $9003          ; VRC6 gra z normalna predkoscia
        sta muted
        ; dalej: startChapter 0
        lda #0
.endproc

.proc startChapter         ; A = rozdzial
        sta chapter
        tax
        lda CH_BANK,x
        sta bank
        jsr setBank
        lda CH_LO,x
        sta src
        lda CH_HI,x
        sta src+1
        lda CH_MIN,x
        sta minutes
        lda CH_SEC,x
        sta seconds
        lda #0
        sta count
        sta idle
        sta dst
        sta ended
        lda #RING
        sta dst+1
        lda #$FF           ; pierwszy takt jest zerowym taktem sekundy
        sta clock
        sta clock+1
        lda #$0F
        sta $4015          ; przerywa probke
        lda #1
        sta playing
        rts
.endproc

; ----------------------------------------------------------------------------
; Jeden takt muzyki.
.proc tick
        lda playing
        bne run
        rts
run:    inc clock
        bne :+
        inc clock+1
:       lda clock
        cmp RATE
        bne timeDone
        lda clock+1
        cmp RATE+1
        bne timeDone
        lda #0
        sta clock
        sta clock+1
        inc seconds
        lda seconds
        cmp #60
        bne timeDone
        lda #0
        sta seconds
        inc minutes
timeDone:
        lda idle
        beq read
        dec idle
        rts
read:   jsr get
        sta changed
        cmp #0
        bne decode
        jsr get            ; cisza na laczu: tyle taktow bez zmian
        tax
        beq finish
        dex
        stx idle
        rts
finish: ldx chapter
        inx
        cpx CHAPTERS
        bcs over
        stx chapter        ; kazdy rozdzial jest spakowany z pustym oknem
        lda #0
        sta dst
        lda #RING
        sta dst+1
        jmp read
over:   lda FLAGS
        and #4
        beq stop
        lda LOOP
        jsr startChapter
        jmp read
stop:   sta playing
        lda #1
        sta ended
        jmp silence

decode: lda #0
        sta hiDirty
        lda changed
        and #$01
        beq :+
        ldx #0
        jsr readPulse
:       lda changed
        and #$02
        beq :+
        ldx #3
        jsr readPulse
:       lda changed
        and #$04
        beq :+
        ldx #6
        jsr readPulse
:       lda changed
        and #$08
        beq :+
        jsr get
        sta noi
        and #$10
        beq :+
        jsr get
        sta noi+1
:       lda changed
        and #$10
        beq :+
        ldx #0
        jsr readVrc
:       lda changed
        and #$20
        beq :+
        ldx #3
        jsr readVrc
:       lda changed
        and #$40
        beq :++
        jsr get
        sta saw
        and #$40
        beq :+
        jsr get
        sta saw+1
:       bit saw
        bpl :+
        jsr get
        sta saw+2
:       lda changed
        bpl write
        jsr get
        sta dmcEvent
        ; dalej: write
.endproc

; Wpisuje do ukladu kanaly z maski `changed`.
.proc write
        lsr changed
        bcc w1
        lda muted
        and #1
        cmp #1
        lda p1
        bcc :+
        lda #0
:       ora #$30
        sta $4000
        lda p1+1
        sta $4002
        lda hiDirty
        lsr
        bcc w1
        lda p1+2
        sta $4003
w1:     lsr changed
        bcc w2
        lda muted
        and #2
        cmp #1
        lda p2
        bcc :+
        lda #0
:       ora #$30
        sta $4004
        lda p2+1
        sta $4006
        lda hiDirty
        and #2
        beq w2
        lda p2+2
        sta $4007
w2:     lsr changed
        bcc w3
        lda muted
        and #4
        bne triOff
        lda tri
        bpl triOff
        lda tri+1
        sta $400A
        lda tri+2
        sta $400B
        lda #$FF
        bne triSet
triOff: lda #$80
triSet: sta $4008
        lda #$C0           ; od razu przeladowuje licznik trojkata
        sta $4017
w3:     lsr changed
        bcc w4
        lda muted
        and #8
        cmp #1
        lda noi
        and #$0F
        bcc :+
        lda #0
:       ora #$30
        sta $400C
        lda noi+1
        sta $400E
        lda #$F8
        sta $400F
w4:     lsr changed
        bcc w5
        lda muted
        and #$10
        cmp #1
        lda v1
        and #$7F
        bcc :+
        lda #0
:       sta $9000
        lda v1+1
        sta $9001
        lda v1+2
        sta $9002
w5:     lsr changed
        bcc w6
        lda muted
        and #$20
        cmp #1
        lda v2
        and #$7F
        bcc :+
        lda #0
:       sta $A000
        lda v2+1
        sta $A001
        lda v2+2
        sta $A002
w6:     lsr changed
        bcc w7
        lda muted
        and #$40
        cmp #1
        lda saw
        and #$3F
        bcc :+
        lda #0
:       sta $B000
        lda saw+1
        sta $B001
        lda saw+2
        sta $B002
w7:     lsr changed
        bcc done
        ldx dmcEvent
        bpl level
        lda #$0F
        sta $4015
        cpx #$FF
        beq done
        lda muted
        bmi done
        txa
        and #$7F
        tax
        lda SMP_BANK,x
.ifdef NSF
        sta $5FFC
        ora #1
        sta $5FFD
.else
        sta $C000
.endif
        lda SMP_LEVEL,x
        sta $4011
        lda SMP_RATE,x
        sta $4010
        lda SMP_ADDR,x
        sta $4012
        lda SMP_LEN,x
        sta $4013
        lda #$1F
        sta $4015
done:   rts
level:  stx $4011
        rts
.endproc

.proc readPulse            ; X = 0, 3, 6: kanal 2A03
        stx tmpIndex
        jsr get
        ldx tmpIndex
        sta shadow,x
        and #$10
        beq :+
        jsr get
        ldx tmpIndex
        sta shadow+1,x
:       ldx tmpIndex
        lda shadow,x
        and #$20
        beq :+
        jsr get
        ldx tmpIndex
        ora #$F8           ; najdluzszy licznik dlugosci
        cmp shadow+2,x
        beq :+             ; zapis tej samej wartosci tylko zerwalby faze
        sta shadow+2,x
        lda hiBit,x
        ora hiDirty
        sta hiDirty
:       lda shadow,x
        and #$CF
        sta shadow,x
        rts
hiBit:  .byte 1,0,0,2,0,0,4
.endproc

.proc readVrc              ; X = 0 albo 3
        stx tmpIndex
        jsr get
        ldx tmpIndex
        sta v1,x
        asl
        bcc :+
        jsr get
        ldx tmpIndex
        sta v1+1,x
        jsr get
        ldx tmpIndex
        sta v1+2,x
:       rts
.endproc

.proc silence
        lda #$30
        sta $4000
        sta $4004
        sta $400C
        lda #$80
        sta $4008
        lda #$C0
        sta $4017
        lda #0
        sta $9000
        sta $A000
        sta $B000
        lda #$0F
        sta $4015
        rts
.endproc

.zeropage
tmpIndex: .res 1

.ifndef NSF
.include "cartridge.s"
.endif
