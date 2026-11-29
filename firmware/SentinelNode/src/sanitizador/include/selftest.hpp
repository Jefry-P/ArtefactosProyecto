#pragma once
// Autoprueba de laboratorio del Sanitizador (tareas 2.1/2.2), APAGADA por
// defecto. Sirve para lanzar auditorías reales en la placa mientras no exista
// pantalla de la app que envíe sanitizador.*. NO sustituye la prueba por BLE.
//
// Activación SOLO en compilación local, nunca en Git:
//   -DSENTINEL_SANITIZADOR_SELFTEST=1 -include C:/artefactos/sanitizador_selftest.h
// Ese archivo (fuera del repo) define:
//   SELFTEST_SSID, SELFTEST_PASSWORD   red propia autorizada
//   SELFTEST_EPOCH                     hora UTC aproximada (segundos)
//   SELFTEST_DNS, SELFTEST_PORTAL      destinos de la auditoría
//   SELFTEST_HTTPS_OK, SELFTEST_HTTPS_BAD  un HTTPS válido y uno inválido
// Opcional (encargo B): SELFTEST_AP_SSID y SELFTEST_AP_PASSWORD (8–63) para
// encender la pasarela 192.168.50.1/24 tras las auditorías.
// Opcional (encargo C): SELFTEST_BLOCK_DOMAIN, dominio que se bloquea (con
// subdominios) al configurar el AP; desde el cliente debe dar NXDOMAIN.
// Opcional (encargo D): SELFTEST_DOH_ENDPOINT ("https://.../dns-query") y
// SELFTEST_DOH_CA (PEM de la CA raíz, <= 1536 bytes) para configure_doh.
#ifndef SENTINEL_SANITIZADOR_SELFTEST
#define SENTINEL_SANITIZADOR_SELFTEST 0
#endif
#if SENTINEL_SANITIZADOR_SELFTEST
#if !defined(SELFTEST_SSID) || !defined(SELFTEST_PASSWORD) ||                 \
    !defined(SELFTEST_EPOCH) || !defined(SELFTEST_DNS) ||                       \
    !defined(SELFTEST_PORTAL) || !defined(SELFTEST_HTTPS_OK) ||                \
    !defined(SELFTEST_HTTPS_BAD)
#error "Autoprueba activada sin C:/artefactos/sanitizador_selftest.h completo"
#endif
#endif
