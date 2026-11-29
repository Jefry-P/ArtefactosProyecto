import {useLayoutEffect, useRef, useState, type FormEvent} from 'react';
import {useStore} from 'zustand';
import {liveSnapshot, runCommand, useAction} from '../../actions';
import {connectivityConfigured, mqttDiscovery, operationAvailable, type NodeRequest} from '../../protocol';
import {nodeStore} from '../../store';
import './provisioning-dialog.css';

type Props = {
  activate: boolean;
  manual: boolean;
  close: () => void;
  entered: () => void;
  restoreFocus: () => void;
};

const ceboMode = {operation: 'set_mode', args: {mode: 'cebo'}} as const;

export default function ProvisioningDialog({activate, manual, close, entered, restoreFocus}: Props) {
  const state = useStore(nodeStore);
  const dialog = useRef<HTMLDialogElement>(null);
  const title = useRef<HTMLHeadingElement>(null);
  const firstField = useRef<HTMLInputElement>(null);
  const [editing, setEditing] = useState(!activate || manual);
  const [error, setError] = useState<string | null>(null);
  const {busy, run} = useAction(setError);
  const snapshot = liveSnapshot(state);
  const configured = connectivityConfigured(snapshot);
  const discovery = mqttDiscovery(snapshot);
  const [brokerMode, setBrokerMode] = useState<'automatic' | 'manual' | null>(manual ? 'manual' : null);
  const supportsDiscovery = discovery !== undefined;
  const automatic = supportsDiscovery && (brokerMode ?? (configured === true && discovery === 'manual' ? 'manual' : 'automatic')) === 'automatic';
  const profile = snapshot?.payload.profile;
  const transitioning = snapshot?.payload.phase === 'transitioning';
  const ble = state.links.ble === 'connected';
  const mustIdle = profile !== undefined && profile !== 'idle';
  const formVisible = ble && !!snapshot && !transitioning && !mustIdle && busy !== 'idle' &&
    (editing || configured === false || busy === 'save');
  const canContinue = configured === true && (profile === 'cebo' && snapshot?.payload.phase === 'ready' ||
    ble && operationAvailable(snapshot, ceboMode));
  const restore = useRef(restoreFocus);

  useLayoutEffect(() => {
    const element = dialog.current!;
    element.showModal();
    title.current?.focus();
    return () => {
      if (element.open) element.close();
      queueMicrotask(() => { if (!element.open) restore.current(); });
    };
  }, []);

  function moveToIdle() {
    void run('idle', async signal => {
      await runCommand({operation: 'set_mode', args: {mode: 'idle'}}, {channel: 'ble', signal});
      await runCommand({operation: 'get_state', args: {}}, {
        channel: 'ble', signal, confirms: next => liveSnapshot(next)?.payload.profile === 'idle',
      });
      setEditing(true);
      requestAnimationFrame(() => firstField.current?.focus());
    });
  }

  function save(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    if (!formVisible || busy) return;
    const form = event.currentTarget;
    const password = form.elements.namedItem('wifi_password') as HTMLInputElement;
    const uri = form.elements.namedItem('mqtt_uri') as HTMLInputElement | null;
    const request: Extract<NodeRequest, {operation: 'configure_connectivity'}> = {
      operation: 'configure_connectivity',
      args: {
        ssid: firstField.current!.value, wifi_password: password.value,
        ...(uri ? {mqtt_uri: uri.value} : {}),
      },
    };
    password.value = '';
    if (uri) uri.value = '';
    void run('save', async signal => {
      try {
        await runCommand(request, {
          channel: 'ble', signal,
          confirms: snapshot?.version === 2 && configured !== null ? next => {
            const current = liveSnapshot(next);
            return connectivityConfigured(current) === true &&
              (!supportsDiscovery || mqttDiscovery(current) === (automatic ? 'idle' : 'manual'));
          } : undefined,
        });
        form.reset();
        setEditing(false);
        title.current?.focus();
      } finally {
        request.args.ssid = '';
        request.args.wifi_password = '';
        delete request.args.mqtt_uri;
      }
    });
  }

  function continueToCebo() {
    if (!canContinue) return;
    if (profile === 'cebo') return entered();
    void run('continue', async signal => {
      await runCommand(ceboMode, {channel: 'ble', signal});
      await runCommand({operation: 'get_state', args: {}}, {
        channel: 'ble', signal, confirms: next => {
          const current = liveSnapshot(next)?.payload;
          return current?.profile === 'cebo' && current.phase === 'ready';
        },
      });
      entered();
    });
  }

  return <dialog className="provisioning-dialog" ref={dialog} aria-labelledby="provisioning-title"
    aria-describedby="provisioning-status" onCancel={event => { event.preventDefault(); close(); }}>
    <header className="section-top">
      <h2 id="provisioning-title" ref={title} tabIndex={-1}>Conectividad del nodo</h2>
      <button type="button" className="subtle" aria-label="Cerrar aprovisionamiento" onClick={close}>×</button>
    </header>
    <p id="provisioning-status" role="status">Configuración Wi-Fi y MQTT {configured === true
      ? 'guardada en el nodo' : configured === false ? 'pendiente de guardar' : 'sin confirmar'}.</p>
    {configured === true && discovery !== undefined && <p className="muted">{discovery === 'manual'
      ? 'Broker manual guardado.' : 'Búsqueda automática del broker guardada.'}</p>}
    {!ble && <p className="muted">Conecta el nodo por Bluetooth en General para guardar la configuración.</p>}
    {ble && (!snapshot || transitioning) && <p className="muted">Espera el estado actual del nodo o vuelve a consultar en General.</p>}
    {mustIdle && (editing || configured === false) && <p className="muted">
      Pasa a Reposo para guardar la configuración. Esta acción detiene el perfil actual.
    </p>}
    {error && <p className="inline-error" role="alert">{error}</p>}
    {ble && (busy === 'idle' || mustIdle && !transitioning && (editing || configured === false)) &&
      <button type="button" disabled={!!busy} aria-busy={busy === 'idle'} onClick={moveToIdle}>Pasar a Reposo</button>}
    {formVisible && <form onSubmit={save} autoComplete="off">
      <fieldset disabled={!!busy}>
        <label className="field"><span>SSID de red autorizada</span><input ref={firstField} required name="ssid" maxLength={32}/></label>
        <label className="field"><span>Contraseña Wi-Fi</span><input name="wifi_password" type="password" maxLength={63} autoComplete="new-password"/></label>
        {supportsDiscovery && <label className="field"><span>Conexión al broker MQTT</span>
          <select value={automatic ? 'automatic' : 'manual'}
            onChange={event => setBrokerMode(event.target.value === 'manual' ? 'manual' : 'automatic')}>
            <option value="automatic">Buscar automáticamente</option>
            <option value="manual">Introducir URI manualmente</option>
          </select>
        </label>}
        {!automatic && <label className="field"><span>URI MQTT del nodo</span><input required name="mqtt_uri"
          type="url" placeholder="mqtt://192.168.1.10:1883" maxLength={256} autoComplete="off"/></label>}
        <button type="submit" aria-busy={busy === 'save'}>Guardar configuración por BLE</button>
      </fieldset>
    </form>}
    <div className="card-actions">
      {activate && configured === true && !(manual && editing) &&
        <button type="button" disabled={!canContinue || !!busy} aria-busy={busy === 'continue'} onClick={continueToCebo}>Continuar a Cebo</button>}
      {ble && snapshot && !transitioning && !editing && configured !== false &&
        <button type="button" className="subtle" disabled={!!busy} onClick={() => {
          setEditing(true);
          requestAnimationFrame(() => firstField.current?.focus());
        }}>{configured === true ? 'Cambiar configuración' : 'Configurar por BLE'}</button>}
      <button type="button" className="subtle" onClick={close}>{busy ? 'Cerrar y dejar de esperar' : 'Cancelar'}</button>
    </div>
  </dialog>;
}
