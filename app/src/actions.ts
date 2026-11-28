import {useEffect, useRef, useState} from 'react';
import {controller} from './controller';
import type {NodeRequest} from './protocol';
import {nodeStore, type NodeStore} from './store';
import type {Channel} from './transports/types';

const commandTimeout = 12000;
const noConfirmation = 'El nodo no confirmó la orden a tiempo. Consulta su estado antes de repetirla.';

export function liveSnapshot(state: NodeStore) {
  const snapshot = state.snapshot;
  return !state.stale && snapshot?.boot_id === state.metadata?.boot_id ? snapshot : null;
}

export function useAction(reportError: (error: string | null) => void) {
  const [busy, setBusy] = useState<string | null>(null);
  const pending = useRef<AbortController | null>(null);
  useEffect(() => () => pending.current?.abort(), []);

  async function run(action: string, apply: (signal: AbortSignal) => Promise<void>) {
    if (pending.current) return;
    const operation = new AbortController();
    pending.current = operation;
    setBusy(action);
    reportError(null);
    try {
      await apply(operation.signal);
    } catch (error) {
      if (!operation.signal.aborted) {
        reportError(error instanceof Error ? error.message : 'No se pudo completar la operación.');
      }
    } finally {
      pending.current = null;
      if (!operation.signal.aborted) setBusy(null);
    }
  }

  return {busy, run};
}

export function runCommand(
  request: NodeRequest,
  {channel, signal, confirms, onSent}: {
    channel?: Channel;
    signal: AbortSignal;
    confirms?: (state: NodeStore) => boolean;
    onSent?: (id: string) => void;
  },
): Promise<void> {
  const initial = nodeStore.getState();
  const preferred = channel ?? (initial.links.ble === 'connected' ? 'ble' : 'mqtt');
  return new Promise((resolve, reject) => {
    const dispatch = new AbortController();
    let id: string | undefined;
    let unsubscribe = () => {};
    const finish = (error?: unknown) => {
      unsubscribe();
      clearTimeout(timer);
      signal.removeEventListener('abort', cancel);
      dispatch.abort();
      if (error === undefined) resolve();
      else reject(error);
    };
    const cancel = () => finish(signal.reason);
    const timer = setTimeout(() => finish(new Error(noConfirmation)), commandTimeout);
    const check = (state: NodeStore) => {
      const command = state.commands.find(item => item.id === id);
      if (state.deviceId !== initial.deviceId ||
          (initial.metadata && state.metadata?.boot_id !== initial.metadata.boot_id) ||
          state.links[preferred] !== 'connected') {
        finish(new Error('El enlace o el arranque cambió. Consulta el estado antes de repetir la orden.'));
      } else if (command?.status === 'rejected' || command?.status === 'interrupted') {
        const error = command.error ?? 'sin diagnóstico';
        finish(new Error(`El nodo no confirmó la orden (${error}).`));
      } else if (command?.status === 'applied' && (!confirms || confirms(state))) {
        finish();
      }
    };
    if (signal.aborted) return cancel();
    signal.addEventListener('abort', cancel, {once: true});
    unsubscribe = nodeStore.subscribe(check);
    void controller.send(request, preferred, dispatch.signal).then(commandId => {
      if (dispatch.signal.aborted) return;
      id = commandId;
      onSent?.(commandId);
      check(nodeStore.getState());
    }, finish);
  });
}
