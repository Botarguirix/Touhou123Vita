# Prueba del modo red con dos Vitas

Complementa `docs/TECLADO_Y_ADHOC.md`. Código: `recomp/vita/net_vita.c`. Nada de esto se ha ejecutado en hardware todavía; cada paso dice qué línea del trace lo confirma.

## Preparación (en las dos Vitas)

1. Mismo VPK y mismos archivos de juego en `ux0:data/touhou123vita/`.
2. Crear `adhoc.txt` (vacío) en esa carpeta. Para la prueba B, `wifi.txt` y `peer-ip.txt` en su lugar.
3. Si el trace muestra `sceNetAdhocMatchingStart ... 0x80412108` mientras el Wi-Fi está conectado, desconectar el Wi-Fi de la Vita y reintentar (el código reintenta cada 5 s).

## Prueba A: ad-hoc

| # | Qué hacer | Qué debe verse en el trace |
|---|---|---|
| A1 | Abrir el juego en las dos Vitas, a menos de 1 m | `# net: ad-hoc mode`, `sceNetAdhocInit -> 00000000`, `sceNetAdhocMatchingCreate -> 0` o más, `sceNetAdhocMatchingStart ... -> 00000000` |
| A2 | Esperar unos 10 s | `matching event 1 from 169.254.x.x` y luego `PAIRED with ...` en las dos |
| A3 | Menú Network: una como Servidor, la otra como Cliente (escribir cualquier IP) | `bind socket ... -> 00000000`, `first datagrams sent`, `first datagrams received` |
| A4 | Pelea completa, dos veces | Sin desincronización; anotar `sendto` fallidos |

Si A2 no llega a `PAIRED`, anotar qué números de evento aparecen: los de `SceNetAdhocMatching` son hipótesis (los de la PSP).

## Prueba B: Wi-Fi por router (aísla el juego de la capa ad-hoc)

Con las dos Vitas en el mismo router, `wifi.txt` y `peer-ip.txt` con la IP de la otra (el trace imprime `this Vita's address is ...` cada 10 s). Si B funciona y A no, el fallo está en el emparejamiento ad-hoc, no en el netcode del juego.

## Qué enviar de vuelta

Las líneas `# net:` y `# adhoc:` del trace de las dos Vitas, y en A4 el momento exacto de cualquier congelamiento.
