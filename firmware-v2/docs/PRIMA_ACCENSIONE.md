# Prima accensione

Il firmware non è mai stato provato su una scheda vera. Questo motore può ferire polsi e dita:
segui i passi in ordine e fermati se qualcosa non torna.

## Prima di dare tensione

- Motore fissato al banco, **senza volante** e senza cavo a spirale, niente che possa impigliarsi.
- Pulsante di emergenza sui 24 V, a portata di mano, e fusibile.
- Resistenza di frenatura collegata ad AUX, lontana dalla plastica.
- Collegamenti confrontati con [HARDWARE.md](HARDWARE.md) e con lo schema della tua scheda.
- Se l'alimentatore ha il limite di corrente, mettilo a 2–3 A per le prime prove.

## 1. Caricare il firmware

1. Prima di sostituire il firmware originale, salvane una copia con STM32CubeProgrammer.
2. Metti la scheda in DFU con il suo interruttore, oppure collega un ST-Link.
3. Carica `srp_firmware.hex` con STM32CubeProgrammer. Dopo la prima volta basta il comando
   "riavvia in DFU" del configuratore.

In Windows deve comparire il controller "SIM Race PRO 2" (`joy.cpl`).

## 2. Controlli a motore spento

Il motore resta spento finché non lo calibri e lo abiliti. Con il configuratore controlla che:

- la tensione letta corrisponda a quella misurata col tester; se è sbagliata cambia `motor.vbus_divider`;
- la temperatura sia vicina a quella della stanza;
- girando il motore a mano di un giro l'angolo cambi di 360°; se no correggi `motor.encoder_cpr`;
- dopo un giro completo risulti trovato l'indice dell'encoder;
- pedali, pulsanti ed encoder del volante si muovano;
- l'errore "flash" della prima accensione sparisca dopo il primo salvataggio e un riavvio.

## 3. Calibrare

1. Al banco, senza l'elettronica del volante, metti `motor.require_wheel` a 0. **Rimettilo a 1 dopo.**
2. Mani lontane: **il motore gira da solo**, circa un giro in un verso e uno nell'altro, per una ventina di secondi.
3. Avvia la calibrazione. Se finisce senza errori controlla `cal.resistance`: per questi motori mi
   aspetto alcuni decimi di ohm.
4. Salva.

Se fallisce, le cause più probabili sono una fase scollegata, `motor.pole_pairs` o
`motor.encoder_cpr` sbagliati, oppure il motore bloccato.

## 4. Prima coppia

1. Metti `ffb.torque_limit_nm` a 0,5 e `motor.current_limit` a 2.
2. Metti `motor.enable` a 1. Il motore fa un piccolo scatto (fino a circa 12°) per allinearsi: non trattenerlo.
3. Gira a mano: la molla deve **riportare verso il centro**. Se spinge via dal centro premi l'emergenza.
4. Prova i distacchi: togli la USB, sgancia il volante (con `require_wheel` a 1), premi l'emergenza.
   Ogni volta la coppia deve sparire subito.

## 5. Tarare la coppia

`motor.torque_constant` parte da 1,0 N·m/A, un valore alto scelto apposta: la coppia vera sarà
probabilmente più bassa di quella indicata. Per misurarla blocca una leva di lunghezza nota sul motore,
tira con una bilancia da valigie e confronta: coppia = kg × 9,81 × metri. Poi correggi il valore.

Solo ora monta il volante, metti il centro e alza la coppia a passi. Resta a 2–3 N·m per le prime ore.

## 6. In gioco

- Se il gioco spinge dalla parte sbagliata, metti `ffb.invert` a 1. Se sterza al contrario, `steer.invert` a 1.
- **Lascia margine sul cavo a spirale.** Se il volante corre da solo verso il fine corsa lo supera:
  nella simulazione di quasi 50° con 4 N·m. Con un cavo da ±450° non superare 720° di rotazione totale.

## Cosa verificare per la prima volta

Nessuna di queste cose è stata provata: pilotaggio di potenza e lettura delle correnti, tempi morti,
I2C sui pin dell'encoder M1 e attraverso i contatti magnetici, [display](DISPLAY.md), scrittura in flash,
riconoscimento del force feedback in Windows e nei giochi, disturbi del motore su encoder e pedali.
