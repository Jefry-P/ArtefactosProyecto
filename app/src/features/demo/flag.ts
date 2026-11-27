// Demo mode is decided at build time: VITE_SENTINEL_DEMO=1 npm run ...
// Optional chaining keeps this module safe when the code runs under Node (tests),
// where import.meta.env does not exist.
const env = (import.meta as unknown as {env?: Record<string, unknown>}).env;
export const demoMode: boolean = env?.VITE_SENTINEL_DEMO === '1';
