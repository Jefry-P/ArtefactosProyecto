import {Capacitor, type PluginListenerHandle} from '@capacitor/core';
import {BluetoothLe, dataViewToHexString, hexStringToDataView} from '@capacitor-community/bluetooth-le';
import {
  BLE_UUIDS, BleAssembler, decodeAnyMessage, decodeAnyMetadata, encodeAnyMessage, fragmentMessage,
  type AnyMessage, type AnyMetadata,
} from '@sentinel/contracts';
import type {Transport, TransportSink, TransportStatus} from './types';
import {isOrphanFragment, dropReason} from './fragments';

type BleBridge = Pick<typeof BluetoothLe, 'initialize' | 'isEnabled' | 'requestEnable' | 'requestDevice' |
  'addListener' | 'connect' | 'isBonded' | 'createBond' | 'startNotifications' | 'read' | 'write' | 'disconnect'>;
type BleSession = {
  deviceId?: string;
  ready: boolean;
  abort: AbortController;
  listeners: PluginListenerHandle[];
  assembler: BleAssembler;
  transferId: number;
  queue: Promise<void>;
  assemblyTimer?: ReturnType<typeof setTimeout>;
  pollTimer?: ReturnType<typeof setInterval>;
};

const GATT_TIMEOUT = 5000;
const BRIDGE_TIMEOUT = GATT_TIMEOUT + 1000;
const TRANSFER_TIMEOUT = 10000;
const USER_TIMEOUT = 120000;
const disconnected = () => new Error('BLE desconectado. Vuelve a conectar el nodo.');

function bytes(value: string | DataView | undefined) {
  if (value === undefined) throw new Error('BLE: respuesta sin datos.');
  const view = typeof value === 'string' ? hexStringToDataView(value) : value;
  return new Uint8Array(view.buffer, view.byteOffset, view.byteLength);
}

async function within<T>(start: () => Promise<T>, ms: number, signal?: AbortSignal): Promise<T> {
  if (signal?.aborted) throw disconnected();
  let timer: ReturnType<typeof setTimeout> | undefined;
  let abort: () => void = () => {};
  const interrupted = new Promise<never>((_, reject) => {
    abort = () => reject(disconnected());
    signal?.addEventListener('abort', abort, {once: true});
    timer = setTimeout(() => reject(new Error('BLE: la operación excedió el tiempo de espera.')), ms);
  });
  try {
    return await Promise.race([interrupted, Promise.resolve().then(() => {
      if (signal?.aborted) throw disconnected();
      return start();
    })]);
  } finally {
    clearTimeout(timer);
    signal?.removeEventListener('abort', abort);
  }
}

export class BleTransport implements Transport {
  readonly channel = 'ble' as const;
  private session?: BleSession;
  private closing = Promise.resolve();

  constructor(
    private sink: TransportSink,
    private bridge: BleBridge = BluetoothLe,
    private platform = () => Capacitor.getPlatform(),
  ) {}

  async connect(): Promise<AnyMetadata> {
    if (this.platform() !== 'android') throw new Error('BLE requiere la app Android.');
    if (this.session && !this.session.ready) throw new Error('Ya hay una conexión BLE en curso.');
    if (this.session) this.close(this.session, 'disconnected');

    const session: BleSession = {
      ready: false, abort: new AbortController(), listeners: [], assembler: new BleAssembler(),
      transferId: 0, queue: Promise.resolve(),
    };
    this.session = session;
    this.sink.status('ble', 'connecting');
    const {signal} = session.abort;

    try {
      await this.closing;
      await within(() => this.bridge.initialize({androidNeverForLocation: true}), USER_TIMEOUT, signal);
      const enabled = await within(() => this.bridge.isEnabled(), BRIDGE_TIMEOUT, signal);
      if (!enabled.value) await within(() => this.bridge.requestEnable(), USER_TIMEOUT, signal);
      const {deviceId} = await within(() => this.bridge.requestDevice({services: [BLE_UUIDS.service]}), USER_TIMEOUT, signal);
      session.deviceId = deviceId;

      // Use the plugin bridge directly. BleClient's process-wide queue can keep
      // disconnect and reconnect behind a GATT call whose callback never comes.
      await this.listen(session, `disconnected|${deviceId}`, () => this.close(session, 'disconnected'));
      await within(() => this.bridge.connect({deviceId, timeout: 15000}), 16000, signal);
      const bonded = await within(() => this.bridge.isBonded({deviceId}), BRIDGE_TIMEOUT, signal);
      if (!bonded.value) await within(() => this.bridge.createBond({deviceId, timeout: USER_TIMEOUT}), USER_TIMEOUT + 1000, signal);

      // Firmware requires SC+MITM on protected operations. A bond alone is insufficient.
      const metadata = await this.read(session, deviceId);
      const {service, output} = BLE_UUIDS;
      await this.listen(session, `notification|${deviceId}|${service}|${output}`, value => {
        this.receive(session, metadata.device_id, value);
      });
      await within(() => this.bridge.startNotifications({deviceId, service, characteristic: output, timeout: GATT_TIMEOUT}), BRIDGE_TIMEOUT, signal);
      if (signal.aborted) throw disconnected();
      session.ready = true;
      this.sink.status('ble', 'connected');
      return metadata;
    } catch {
      if (signal.aborted) throw disconnected();
      this.close(session, 'error');
      throw new Error('BLE: revisa permisos de dispositivos cercanos, Bluetooth, ventana física y código de la pantalla local (OLED o serie de pruebas habilitada).');
    }
  }

  private async listen(session: BleSession, event: string, callback: (value: string | DataView | undefined) => void) {
    const {signal} = session.abort;
    await within(async () => {
      const listener = await this.bridge.addListener(event, result => {
        if (!signal.aborted) callback(result?.value);
      });
      if (signal.aborted) await listener.remove().catch(() => {});
      else session.listeners.push(listener);
    }, BRIDGE_TIMEOUT, signal);
  }

  private receive(session: BleSession, nodeId: string, value: string | DataView | undefined) {
    try {
      const packet = bytes(value);
      // Tail of a transfer whose start this session never saw: nothing to decode, nothing to report.
      if (isOrphanFragment(packet, session.assemblyTimer !== undefined)) return;
      session.assemblyTimer ??= setTimeout(() => {
        this.resetAssembly(session);
        this.sink.error('BLE: expiró un mensaje incompleto; vuelve a consultar estado.');
      }, TRANSFER_TIMEOUT);
      const complete = session.assembler.push(packet, performance.now());
      if (!complete) return;
      this.resetAssembly(session);
      const message = decodeAnyMessage(complete);
      if (message.device_id !== nodeId) throw new Error('wrong_node');
      this.sink.message(message, 'ble', false);
    } catch (error) {
      this.resetAssembly(session);
      this.sink.error(`BLE: mensaje inválido descartado (${dropReason(error)}); consulta estado o repite recuperación.`);
    }
  }

  private resetAssembly(session: BleSession) {
    clearTimeout(session.assemblyTimer);
    session.assemblyTimer = undefined;
    session.assembler.reset();
  }

  startPolling(refresh: () => Promise<void>) {
    const session = this.session;
    if (!session?.ready) return;
    clearInterval(session.pollTimer);
    session.pollTimer = setInterval(() => {
      if (session.abort.signal.aborted) return;
      void refresh().catch(() => {
        if (!session.abort.signal.aborted) this.sink.error('BLE: no se pudo refrescar el estado.');
      });
    }, 5000);
  }

  private async read(session: BleSession, deviceId: string) {
    const {service, metadata} = BLE_UUIDS;
    const value = await within(() => this.bridge.read({deviceId, service, characteristic: metadata, timeout: GATT_TIMEOUT}),
      BRIDGE_TIMEOUT, session.abort.signal);
    return decodeAnyMetadata(bytes(value.value));
  }

  // GATT work is serialized within a session, including all fragments of each send.
  private async enqueue<T>(operation: (session: BleSession, deviceId: string) => Promise<T>): Promise<T> {
    const session = this.session;
    if (!session?.ready || !session.deviceId) throw disconnected();
    const {deviceId, abort: {signal}} = session;
    const run = session.queue.then(async () => {
      if (signal.aborted) throw disconnected();
      try {
        const result = await operation(session, deviceId);
        if (signal.aborted) throw disconnected();
        return result;
      } catch (error) {
        if (!signal.aborted) {
          this.close(session, 'disconnected');
          this.sink.error('BLE: se interrumpió la comunicación. Vuelve a conectar el nodo.');
        }
        throw error;
      }
    });
    session.queue = run.then(() => {}, () => {});
    return run;
  }

  async readMetadata() {
    return this.enqueue((session, deviceId) => this.read(session, deviceId));
  }

  async send(message: Extract<AnyMessage, {type: 'command'}>) {
    const body = encodeAnyMessage(message);
    return this.enqueue(async (session, deviceId) => {
      // MTU23 works with the default ATT MTU and matches the firmware framing.
      const packets = fragmentMessage(body, ++session.transferId >>> 0, 23);
      const deadline = performance.now() + TRANSFER_TIMEOUT;
      for (const packet of packets) {
        const remaining = deadline - performance.now();
        if (remaining <= 0) throw new Error('BLE: expiró la transferencia.');
        const value = dataViewToHexString(new DataView(packet.buffer, packet.byteOffset, packet.byteLength));
        await within(() => this.bridge.write({deviceId, service: BLE_UUIDS.service, characteristic: BLE_UUIDS.input,
          value, timeout: Math.min(GATT_TIMEOUT, Math.ceil(remaining))}),
        Math.min(remaining, BRIDGE_TIMEOUT), session.abort.signal);
      }
    });
  }

  private close(session: BleSession, status: TransportStatus) {
    if (this.session !== session) return;
    this.session = undefined;
    session.abort.abort();
    this.resetAssembly(session);
    clearInterval(session.pollTimer);
    this.closing = this.closing.then(async () => {
      const teardown = session.listeners.splice(0).map(listener => within(() => listener.remove(), BRIDGE_TIMEOUT));
      const {deviceId} = session;
      if (deviceId) teardown.push(within(() => this.bridge.disconnect({deviceId}), BRIDGE_TIMEOUT));
      await Promise.allSettled(teardown);
    });
    this.sink.status('ble', status);
  }

  async disconnect() {
    if (this.session) this.close(this.session, 'disconnected');
    await this.closing;
  }
}
