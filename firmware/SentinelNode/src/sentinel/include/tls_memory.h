#pragma once
namespace sentinel {
// Redirige las reservas de mbedTLS a PSRAM (con RAM interna de respaldo).
// El SDK precompilado las hace en RAM interna y, con BLE activo, el bloque
// libre máximo (~31 KB) no alcanza para mbedtls_ssl_setup (-0x7F00).
// Se llama una vez, tras iniciar BLE. No cambia la verificación TLS.
bool configure_tls_memory();
} // namespace sentinel
