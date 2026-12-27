# Schermo da 5 pollici

Quattro pagine nello stile delle F1 2026: griglia di riquadri, marcia al centro, batteria a sinistra,
motore elettrico a destra, giri in basso. Non ci sono loghi né immagini della Ferrari o del gioco.

| Gara | Vettura |
|---|---|
| ![Gara](../display/preview/1_race.png) | ![Vettura](../display/preview/2_car.png) |
| **Pedali** | **Forza** |
| ![Pedali](../display/preview/3_pedals.png) | ![Forza](../display/preview/4_force.png) |

Le anteprime sono disegnate dai comandi che il firmware manda davvero, ma nessuno schermo vero è stato
provato.

## Caricare le immagini

Il firmware disegna tutto copiando pezzi di immagini, quindi nel Nextion Editor non c'è niente da
impaginare e non servono font:

1. Crea un progetto per il tuo modello, orizzontale 800 × 480.
2. Importa le immagini di [`display/pictures`](../display/pictures) **in ordine di numero**: l'indice
   nell'editor deve essere uguale al numero nel nome, da 0 a 11.
3. Lascia vuota la pagina 0.
4. In `Program.s` metti `baud=115200` e `bkcmd=0` prima di `page 0`.
5. Compila e carica con microSD o convertitore USB seriale.

## Cosa si legge

| Riquadro | Significato |
|---|---|
| Barra a sinistra, SOC | carica della batteria in % (l'ultimo 20% è rosso) |
| Barra a destra | motore elettrico: verde verso l'alto quando spinge, rossa verso il basso quando recupera |
| Barra in basso | giri motore |
| In alto | tempo del giro, giro : giri totali, distacco (verde se guadagni, giallo se perdi) |
| Quattro riquadri colorati | temperatura gomme: blu sotto 75 °C, verde fino a 105 °C, rossa oltre |
| Riquadro sotto la marcia | RACE, BOOST, PIT, PAUSA, ATTESA (nessun gioco), FFB OFF, ERRORE. Mostra per un momento la forza quando la cambi |
| TYRE, WING | mescola (S, M, H, I, W) e ala aperta |
| BBAL, FUEL, LAPS, POS | ripartizione freni, carburante, giri che restano con quel carburante, posizione |
| FFB, NM | forza impostata in % e coppia in questo momento |
| TC, ABS | livello, su fondo verde mentre intervengono |

Il distacco è rispetto al tuo miglior giro della sessione. Il carburante è in litri, nei giochi F1 in kg.
I giochi F1 danno i livelli di TC e ABS ma non dicono quando intervengono, quindi lì il fondo non si
accende.

Un trattino vuol dire che il gioco non manda quel dato. Le soglie delle gomme sono mie e uguali per
tutte le mescole.

## Cambiare la grafica

Posizioni, colori e scritte stanno in [`display/build.py`](../display/build.py). Dopo una modifica
rilancialo, ricompila il firmware e ricarica le immagini: i due vanno sempre aggiornati insieme.

Font: Saira Semi Condensed, licenza [OFL](../display/fonts/LICENSE).
