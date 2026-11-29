import {
  checkModuleCommandAdmission, checkNewModuleCommandContext,
  type ModuleCommandContext, type V2AckMessage, type V2AckPayload, type V2AckResult,
  type V2AuditResult, type V2Capabilities, type V2Client, type V2CommandMessage,
  type V2Envelope, type V2ErrorCode, type V2EventMessage, type V2EventPayload,
  type V2LinkState, type V2Message, type V2Metadata, type V2MetricsMessage, type V2MqttDiscovery,
  type V2Rule, type V2SanitizadorModule, type V2ServiceState, type V2StateMessage,
  type V2StatePayload,
} from '@sentinel/contracts';
import {PRIVATE_OPERATIONS, type NodeMessage} from '../../protocol';

// SIMULATED NODE. It is not firmware and it does not run any real module.
// It answers the same v2 contract a real node would, with invented data, so the
// app can be tested without hardware. Every event it emits says origin:"simulated".
export const DEMO_DEVICE_ID = 'sentinel-demo';
const CAPABILITIES: V2Capabilities = {
  ble_control: true, mqtt_control: true, event_journal: true, oled: false, button: false,
  capture: false, detectors: false, honeypot_http: true, honeypot_telnet: true,
  notifications: false, sanitizador: true,
};
type SeedClient = {mac: string; ipv4: string; rssi: number | null; reason: V2Client['rssi_reason']};
const CLIENT_SEEDS: SeedClient[] = [
  {mac: '02:00:00:00:00:11', ipv4: '192.168.50.11', rssi: -47, reason: null},
  {mac: '02:00:00:00:00:12', ipv4: '192.168.50.12', rssi: -58, reason: null},
  {mac: '02:00:00:00:00:13', ipv4: '192.168.50.13', rssi: null, reason: 'not_available'},
  {mac: '02:00:00:00:00:14', ipv4: '192.168.50.14', rssi: -66, reason: null},
  {mac: '02:00:00:00:00:15', ipv4: '192.168.50.15', rssi: null, reason: 'driver_unsupported'},
];
const DOMAINS = ['ads.example', 'news.example', 'tracker.example', 'mail.example', 'cdn.example', 'analytics.example'];
const MAX_RULES = 16, MAX_EVENTS = 64, MAX_CACHE = 32, AUDIT_MS = 1500;
type Phase = 'idle' | 'ready' | 'transitioning';
type SimProfile = 'idle' | 'sanitizador' | 'cebo';
export type SimChannel = 'ble' | 'mqtt';
export type SimLinks = {ble: 'stopped' | 'advertising' | 'connected'; wifi: V2LinkState; mqtt: V2LinkState};
type SimProvisioning = {configured: boolean; mqttMode?: 'automatic' | 'manual'};
export type SimulatedNodeOptions = {
  now?: () => number; bootId?: string; deviceId?: string; profile?: SimProfile;
  links?: SimLinks; provisioning?: SimProvisioning; mqttAvailable?: () => boolean;
};
type CeboModule = Extract<V2StatePayload, {profile: 'cebo'}>['module'];
type CeboValues = Extract<V2AckResult, {kind: 'cebo.stats'}>['values'];
type CeboDetails = Extract<V2EventPayload, {name: 'cebo.interaction'}>['details'];
type CeboCounters = {connections: number; accesses: number; auth_attempts: number; inputs: number; alerts: number};
const zeroCounters = (): CeboCounters => ({connections: 0, accesses: 0, auth_attempts: 0, inputs: 0, alerts: 0});
const CEBO_SOURCES = ['192.0.2.10', '192.0.2.11', '192.0.2.12', '192.0.2.13', '192.0.2.14'];

export class SimulatedNode {
  readonly deviceId: string;
  readonly bootId: string;
  private now: () => number;
  private t0: number;
  private lastUptime = 0;
  private seq = 0;
  private revision = 1;
  private profile: SimProfile = 'idle';
  private lastCommand: string | null = null;
  private readonly provisioning: SimProvisioning;
  private readonly mqttAvailable: () => boolean;
  private discovery: Exclude<V2MqttDiscovery, 'manual'> = 'idle';
  private mqttDue: number | null = null;
  // Sanitizador runtime. It is reset every time the profile is entered.
  private upstream: V2LinkState = 'disconnected';
  private auditStatus: 'idle' | 'running' | 'complete' | 'error' = 'idle';
  private auditJobId: string | null = null;
  private pendingAudit: {jobId: string; due: number} | null = null;
  private lastAudit: V2AuditResult | null = null;
  private gateway: 'stopped' | 'starting' | 'running' = 'stopped';
  private onTicks = 0;
  private dnsQueries = 0;
  private dnsBlocked = 0;
  private dnsCacheHits = 0;
  private dnsFailures = 0;
  private dnsLatency: number | null = null;
  private ticks = 0;
  // Settings kept across profile changes (never secrets).
  private rules: V2Rule[] = [];
  private links: SimLinks = {ble: 'connected', wifi: 'disconnected', mqtt: 'disconnected'};
  // Cebo runtime (simulated interactions only, never real traffic).
  private ceboOn = false;
  private ceboHttp = true;
  private ceboTelnet = true;
  private ceboMax = 6;
  private ceboIdle = 5000;
  private ceboActive = 0;
  private ceboStep = 0;
  private ceboRejected = 0;
  private ceboCounters = {http: zeroCounters(), telnet: zeroCounters()};
  private events: V2EventMessage[] = [];
  private journalSeq = 0;
  private cache = new Map<string, {fingerprint: string; ack: V2AckMessage}>();
  private commands = Promise.resolve();

  constructor(options: SimulatedNodeOptions = {}) {
    this.now = options.now ?? (() => performance.now());
    this.t0 = this.now();
    this.deviceId = options.deviceId ?? DEMO_DEVICE_ID;
    this.bootId = options.bootId ?? `demo-boot-${Date.now().toString(36)}`;
    this.provisioning = options.provisioning ?? {configured: false};
    this.mqttAvailable = options.mqttAvailable ?? (() => true);
    if (options.profile && (options.profile !== 'cebo' || this.provisioning.configured))
      this.profile = options.profile;
    if (options.links) this.setLinks(options.links);
    else if (this.profile === 'cebo') this.startMqtt();
    this.ceboOn = this.profile === 'cebo'; // A seeded Cebo fixture starts with services running.
  }
  currentProfile(): SimProfile { return this.profile; }
  setLinks(links: SimLinks): void {
    this.links = links;
    this.mqttDue = null;
    this.discovery = links.mqtt === 'connected' ? 'found'
      : links.mqtt === 'connecting' ? 'searching' : links.mqtt === 'error' ? 'failed' : 'idle';
  }

  private startMqtt(): void {
    this.setLinks({...this.links, wifi: 'connected', mqtt: 'connecting'});
    this.mqttDue = this.uptime() + 1500;
  }

  uptime(): number {
    this.lastUptime = Math.max(this.lastUptime, Math.max(0, Math.trunc(this.now() - this.t0)));
    return this.lastUptime;
  }
  metadata(): V2Metadata {
    return {version: 2, device_id: this.deviceId, boot_id: this.bootId, revision: this.revision, uptime_ms: this.uptime(), max_message_bytes: 2048};
  }
  state(): V2StateMessage { return this.stateMessage(); }

  /** Process one command and return the messages to deliver, in order. The last one is the final ACK. */
  handle(input: NodeMessage, channel: SimChannel = 'ble'): Promise<V2Message[]> {
    const result = this.commands.then(() => this.process(input, channel));
    this.commands = result.then(() => {});
    return result;
  }

  private async process(input: NodeMessage, channel: SimChannel): Promise<V2Message[]> {
    try {
      if (input.version !== 2 || input.type !== 'command') return [];
      const command: V2CommandMessage = input;
      const context = this.context(channel);
      const early = checkModuleCommandAdmission(command, context);
      if (early) return [this.reject(command.payload.command_id, early)];
      let fingerprint = JSON.stringify(command.payload);
      if (PRIVATE_OPERATIONS.has(command.payload.operation)) {
        const digest = await crypto.subtle.digest('SHA-256', new TextEncoder().encode(fingerprint));
        fingerprint = Array.from(new Uint8Array(digest), byte => byte.toString(16).padStart(2, '0')).join('');
      }
      const cached = this.cache.get(command.payload.command_id);
      if (cached) return cached.fingerprint === fingerprint ? [cached.ack] : [this.reject(command.payload.command_id, 'id_conflict')];
      const late = checkNewModuleCommandContext(command, context);
      if (late) return [this.reject(command.payload.command_id, late)];
      return this.execute(command, fingerprint);
    } catch {
      return []; // A malformed command gets no answer, like a real node that cannot read it.
    }
  }

  /** Called once per second by the transport. Produces audit completion, DNS events and metrics. */
  tick(): V2Message[] {
    this.ticks++;
    const out: V2Message[] = [];
    if (this.profile === 'cebo') {
      if (this.mqttDue !== null && this.uptime() >= this.mqttDue) {
        this.setLinks({...this.links, mqtt: this.mqttAvailable() ? 'connected' : 'error'});
        out.push(this.stateMessage());
      }
      this.ceboTick(out);
      if (this.ceboOn && this.ticks % 2 === 0) out.push(this.ceboMetricsMessage());
      return out;
    }
    if (this.profile !== 'sanitizador') return out;
    if (this.pendingAudit && this.uptime() >= this.pendingAudit.due) {
      const jobId = this.pendingAudit.jobId;
      this.pendingAudit = null;
      const audit: V2AuditResult = {
        job_id: jobId,
        dns: {status: 'ok', evidence: ['dns_answer'], response_ms: 14},
        https: {status: 'ok', evidence: ['https_valid'], response_ms: 96},
        portal: {status: 'warning', evidence: ['portal_redirect'], response_ms: 210},
        connectivity: 'limited', completed_uptime_ms: this.uptime(),
      };
      this.lastAudit = audit;
      this.auditStatus = 'complete';
      this.revision++;
      out.push(this.stateMessage());
      out.push(this.recordEvent({
        journal_seq: ++this.journalSeq, origin: 'simulated', name: 'sanitizador.audit', profile: 'sanitizador',
        code: null, severity: 'info', details: audit,
      }));
    }
    if (this.gateway === 'running') {
      this.onTicks++;
      const dns = this.dnsStep();
      if (dns) out.push(dns);
      if (this.ticks % 2 === 0) out.push(this.metricsMessage());
    }
    return out;
  }

  // ---- execution ----------------------------------------------------------------
  private execute(command: V2CommandMessage, fingerprint: string): V2Message[] {
    const p = command.payload, id = p.command_id;
    const done = (messages: V2Message[]): V2Message[] => {
      const last = messages[messages.length - 1];
      if (last && last.type === 'ack') this.remember(id, fingerprint, last);
      return messages;
    };
    const fail = (code: V2ErrorCode): V2Message[] => done([this.reject(id, code)]);
    const applied = (result: V2AckResult | null = null): V2AckMessage => this.ack(id, {status: 'applied', result});
    switch (p.operation) {
      case 'get_state':
        return done([this.stateMessage(), applied()]);
      case 'set_time':
        return done([applied()]);
      case 'configure_connectivity':
        if (this.profile === 'sanitizador') return fail('invalid_state');
        if (this.profile === 'cebo' && this.links.mqtt !== 'disconnected') return fail('busy');
        this.provisioning.configured = true;
        this.provisioning.mqttMode = p.args.mqtt_uri === undefined ? 'automatic' : 'manual';
        if (this.profile === 'cebo') this.startMqtt();
        this.revision++;
        this.lastCommand = id;
        return done([this.stateMessage(), applied()]);
      case 'set_mode': {
        const mode = p.args.mode;
        if (mode !== 'idle' && mode !== 'sanitizador' && mode !== 'cebo') return fail('not_implemented');
        if (mode === 'cebo' && !this.provisioning.configured) return fail('invalid_state');
        if (mode === this.profile) return done([this.stateMessage(), applied()]);
        const accepted = this.ack(id, {status: 'accepted'});
        const transitioning = this.stateMessage({phase: 'transitioning'});
        this.resetRuntime();
        this.profile = mode;
        if (mode === 'cebo') this.startMqtt();
        this.revision++;
        this.lastCommand = id;
        return done([accepted, transitioning, this.stateMessage(), applied()]);
      }
      case 'read_events': return done(this.readEvents(id, p.args.after_cursor, p.args.limit));
      case 'sanitizador.configure_upstream': {
        if (this.gateway !== 'stopped') return fail('busy');
        if (p.args.ssid === 'DEMO-FALLO') {
          this.upstream = 'error'; this.revision++; this.lastCommand = id;
          return done([this.stateMessage(), applied()]);
        }
        this.upstream = 'connecting'; this.revision++; this.lastCommand = id;
        const connecting = this.stateMessage();
        this.upstream = 'connected'; this.revision++;
        return done([connecting, this.stateMessage(), applied()]);
      }
      case 'sanitizador.configure_ap':
      case 'sanitizador.configure_doh':
        return done([applied()]); // Accepted and discarded: the demo has fixed values.
      case 'sanitizador.audit': {
        if (this.upstream !== 'connected') return fail('upstream_unavailable');
        if (this.auditStatus === 'running') return fail('busy');
        this.auditStatus = 'running'; this.auditJobId = id;
        this.pendingAudit = {jobId: id, due: this.uptime() + AUDIT_MS};
        this.revision++; this.lastCommand = id;
        const state = this.stateMessage();
        return done([state, applied({kind: 'job', job_id: id})]);
      }
      case 'sanitizador.audit_result': {
        const audit = this.lastAudit && this.lastAudit.job_id === p.args.job_id ? this.lastAudit : null;
        return done([applied({kind: 'sanitizador.audit', audit})]);
      }
      case 'sanitizador.gateway_start': {
        if (this.upstream !== 'connected') return fail('upstream_unavailable');
        if (this.gateway !== 'stopped') return done([applied()]);
        const accepted = this.ack(id, {status: 'accepted'});
        this.gateway = 'starting'; this.revision++; this.lastCommand = id;
        const starting = this.stateMessage();
        this.gateway = 'running'; this.revision++;
        return done([accepted, starting, this.stateMessage(), applied()]);
      }
      case 'sanitizador.gateway_stop': {
        this.gateway = 'stopped'; this.revision++; this.lastCommand = id;
        return done([this.stateMessage(), applied()]);
      }
      case 'sanitizador.clients': {
        const page = this.page(this.clientList(), p.args.after, p.args.limit);
        if (!page) return fail('revision_conflict');
        return done([applied({kind: 'sanitizador.clients', clients: page.items, next: page.next, more: page.more})]);
      }
      case 'sanitizador.rules.list': {
        const page = this.page(this.rules, p.args.after, p.args.limit);
        if (!page) return fail('revision_conflict');
        return done([applied({kind: 'sanitizador.rules', rules: page.items, next: page.next, more: page.more})]);
      }
      case 'sanitizador.rules.put': {
        const rule: V2Rule = {...p.args};
        const index = this.rules.findIndex(r => r.rule_id === rule.rule_id);
        if (index < 0 && this.rules.length >= MAX_RULES) return fail('capacity_exceeded');
        if (index < 0) this.rules.push(rule); else this.rules[index] = rule;
        this.revision++; this.lastCommand = id;
        const state = this.stateMessage();
        return done([state, applied({kind: 'sanitizador.rule', rule})]);
      }
      case 'sanitizador.rules.remove': {
        const before = this.rules.length;
        this.rules = this.rules.filter(r => r.rule_id !== p.args.rule_id);
        if (this.rules.length === before) return fail('invalid_args');
        this.revision++; this.lastCommand = id;
        const state = this.stateMessage();
        return done([state, applied({kind: 'sanitizador.rule_removed', rule_id: p.args.rule_id})]);
      }
      case 'cebo.start': {
        if (!this.provisioning.configured) return fail('invalid_state');
        if (this.ceboOn) return done([applied()]);
        this.ceboOn = true; this.revision++; this.lastCommand = id;
        return done([this.stateMessage(), applied()]);
      }
      case 'cebo.stop': {
        this.ceboOn = false; this.ceboActive = 0; this.revision++; this.lastCommand = id;
        return done([this.stateMessage(), applied()]);
      }
      case 'cebo.configure': {
        // The contract fixes http_enabled and telnet_enabled to true: only the limits can change.
        this.ceboMax = p.args.max_connections; this.ceboIdle = p.args.idle_timeout_ms;
        this.ceboActive = Math.min(this.ceboActive, this.ceboMax);
        this.revision++; this.lastCommand = id;
        return done([this.stateMessage(), applied()]);
      }
      case 'cebo.retry_mqtt':
        if (!this.provisioning.configured) return fail('invalid_state');
        this.startMqtt();
        this.revision++;
        this.lastCommand = id;
        return done([this.stateMessage(), applied()]);
      case 'cebo.stats':
        return done([applied({kind: 'cebo.stats', interval_ms: 2000, values: this.ceboValues()})]);
      default:
        return fail('not_implemented'); // Escudo is not simulated.
    }
  }

  private resetRuntime(): void {
    this.setLinks({...this.links, wifi: 'disconnected', mqtt: 'disconnected'});
    this.upstream = 'disconnected'; this.auditStatus = 'idle'; this.auditJobId = null;
    this.pendingAudit = null; this.lastAudit = null; this.gateway = 'stopped';
    this.onTicks = 0; this.dnsQueries = 0; this.dnsBlocked = 0; this.dnsCacheHits = 0;
    this.dnsFailures = 0; this.dnsLatency = null;
    this.ceboOn = false; this.ceboActive = 0; this.ceboStep = 0; this.ceboRejected = 0;
    this.ceboCounters = {http: zeroCounters(), telnet: zeroCounters()};
  }

  private page<T>(list: T[], after: string | null, limit: number): {items: T[]; next: string | null; more: boolean} | null {
    let start = 0;
    if (after !== null) {
      const match = /^c(\d{1,6})$/.exec(after);
      if (!match) return null;
      start = Number(match[1]);
      if (start > list.length) return null;
    }
    const end = start + limit, more = end < list.length;
    return {items: list.slice(start, end), next: more ? `c${end}` : null, more};
  }

  private readEvents(id: string, after: number, limit: number): V2Message[] {
    const from = this.events.length ? this.events[0].payload.journal_seq : 0;
    const to = this.events.length ? this.events[this.events.length - 1].payload.journal_seq : 0;
    const gap = from > 0 && after + 1 < from;
    const pool = this.events.filter(e => e.payload.journal_seq > after).slice(0, Math.min(limit, 8));
    const next = pool.length ? pool[pool.length - 1].payload.journal_seq : after;
    const ack = this.ack(id, {status: 'applied', result: {kind: 'events', next_cursor: next, retained_from: from, retained_to: to, more: next < to, gap}});
    return [...pool, ack];
  }

  // ---- data ---------------------------------------------------------------------
  private gatewayOn(): boolean { return this.gateway === 'running'; }
  private clientList(): V2Client[] {
    if (!this.gatewayOn()) return [];
    return CLIENT_SEEDS.map((s, i) => ({
      mac: s.mac, ipv4: s.ipv4, rssi: s.rssi, rssi_reason: s.reason,
      ipv4_upload_bytes: (i + 1) * 1200 * this.onTicks, ipv4_download_bytes: (i + 1) * 9000 * this.onTicks,
      seen_uptime_ms: this.uptime(),
    }));
  }
  private blocked(domain: string): boolean {
    const hit = (r: V2Rule) => domain === r.domain || (r.include_subdomains && domain.endsWith('.' + r.domain));
    return this.rules.some(r => r.action === 'block' && hit(r)) && !this.rules.some(r => r.action === 'allow' && hit(r));
  }
  // Only blocked or failed queries become journal events. Normal queries are just counted,
  // otherwise the 256-event journal would be flooded and older incidents would be pushed out.
  private dnsStep(): V2EventMessage | null {
    const n = ++this.dnsQueries;
    // Domains the user adds as rules join the simulated query pool, so any rule can be seen working.
    const pool = [...DOMAINS, ...this.rules.map(r => r.domain).filter((d, i, all) => !DOMAINS.includes(d) && all.indexOf(d) === i)];
    const domain = pool[n % pool.length];
    const client = CLIENT_SEEDS[n % CLIENT_SEEDS.length].ipv4;
    const cache = n % 3 === 0;
    let outcome: 'resolved' | 'blocked' | 'failed' = 'resolved';
    let reason: 'allowed' | 'rule_block' | 'cache' | 'timeout' = cache ? 'cache' : 'allowed';
    let latency = cache ? 1 : 18 + (n % 5) * 7;
    if (this.blocked(domain)) { outcome = 'blocked'; reason = 'rule_block'; latency = 1; this.dnsBlocked++; }
    else if (n % 7 === 0) { outcome = 'failed'; reason = 'timeout'; latency = 2000; this.dnsFailures++; }
    else { if (cache) this.dnsCacheHits++; this.dnsLatency = latency; }
    if (outcome === 'resolved') return null;
    return this.recordEvent({
      journal_seq: ++this.journalSeq, origin: 'simulated', name: 'sanitizador.dns', profile: 'sanitizador', code: null,
      severity: outcome === 'failed' ? 'warning' : 'info',
      details: {outcome, domain, client_ipv4: client, cache_hit: false, doh: outcome !== 'blocked', latency_ms: latency, reason},
    });
  }

  // ---- message builders -----------------------------------------------------------
  private context(channel: SimChannel): ModuleCommandContext {
    const ble = channel === 'ble'; // anonymous MQTT is the approved LAN-lab policy; BLE must be secured
    return {channel, authenticated: ble, authorized: ble, encrypted: ble, deviceId: this.deviceId,
      bootId: this.bootId, revision: this.revision, uptimeMs: this.uptime(), profile: this.profile};
  }
  // ---- Cebo (simulated) ------------------------------------------------------------
  private ceboModule(): CeboModule {
    const service = (enabled: boolean): V2ServiceState => ({available: true, status: this.ceboOn && enabled ? 'running' : 'stopped'});
    return {kind: 'cebo', http: service(this.ceboHttp), telnet: service(this.ceboTelnet), active_connections: this.ceboActive,
      max_connections: this.ceboMax, idle_timeout_ms: this.ceboIdle};
  }
  private ceboValues(): CeboValues {
    const per = (c: CeboCounters, active: number) => ({
      connections: c.connections, accesses: c.accesses, auth_attempts: c.auth_attempts, inputs: c.inputs, active_connections: active,
      interactions_per_minute: this.ceboStep ? Math.round(60 * (c.connections + c.accesses + c.auth_attempts + c.inputs) / this.ceboStep) : 0,
      alerts: c.alerts,
    });
    const http = this.ceboCounters.http, telnet = this.ceboCounters.telnet;
    return {http: per(http, Math.ceil(this.ceboActive / 2)), telnet: per(telnet, Math.floor(this.ceboActive / 2)),
      rejected_connections: this.ceboRejected, alerts: http.alerts + telnet.alerts};
  }
  private ceboMetricsMessage(): V2MetricsMessage {
    return this.envelope('metrics', `demo-metrics-${this.seq + 1}`, {scope: 'cebo' as const, interval_ms: 2000, values: this.ceboValues()});
  }
  private ceboNote(severity: 'info' | 'warning' | 'critical', protocol: CeboDetails['protocol'], ip: string, port: number,
    interaction: CeboDetails['interaction'], count: number, windowMs: number, suspicion: CeboDetails['suspicion'], evidence: CeboDetails['evidence']): V2EventMessage {
    return this.recordEvent({
      journal_seq: ++this.journalSeq, origin: 'simulated', name: 'cebo.interaction', profile: 'cebo', code: null, severity,
      details: {source_ipv4: ip, source_port: port, destination_port: protocol === 'http' ? 80 : 23, protocol, interaction,
        path: protocol === 'http' && interaction !== 'connect' ? '/login' : null, count, window_ms: windowMs, suspicion, evidence},
    });
  }
  // A scripted scenario, one step per second. Only notable steps become journal events.
  private ceboTick(out: V2Message[]): void {
    if (!this.ceboOn) return;
    const protocols: Array<CeboDetails['protocol']> = [];
    if (this.ceboHttp) protocols.push('http');
    if (this.ceboTelnet) protocols.push('telnet');
    if (!protocols.length) return;
    const n = ++this.ceboStep;
    const protocol = protocols[n % protocols.length];
    const counters = this.ceboCounters[protocol];
    const ip = CEBO_SOURCES[n % CEBO_SOURCES.length], port = 40000 + n;
    counters.connections++;
    this.ceboActive = Math.min(this.ceboMax, n % 4);
    if (n % 3 === 1) { if (protocol === 'http') counters.accesses++; else counters.inputs++; }
    if (n % 4 === 0) counters.auth_attempts++;
    if (n % 6 === 0) out.push(this.ceboNote('info', protocol, ip, port, 'connect', 1, 1000, 'informational', ['connection_observed']));
    if (n % 8 === 0) { counters.alerts++; out.push(this.ceboNote('warning', protocol, ip, port, 'auth_attempt', 6, 60000, 'medium', ['auth_attempt', 'repeated_auth'])); }
    if (n % 20 === 0) { counters.alerts++; out.push(this.ceboNote('critical', protocol, ip, port, 'auth_attempt', 25, 60000, 'high', ['auth_attempt', 'rate_threshold'])); }
  }

  private envelope<T extends V2Message['type'], P>(type: T, id: string, payload: P): V2Envelope<T, P> {
    return {version: 2, type, device_id: this.deviceId, boot_id: this.bootId, message_id: id, seq: ++this.seq,
      uptime_ms: this.uptime(), timestamp: null, time_quality: 'unknown', payload} as V2Envelope<T, P>;
  }
  private svc(on: boolean): V2ServiceState {
    return {available: true, status: this.gateway === 'running' && on ? 'running' : this.gateway === 'starting' && on ? 'starting' : 'stopped'};
  }
  private moduleState(): V2SanitizadorModule {
    return {
      kind: 'sanitizador', upstream: this.upstream, audit_status: this.auditStatus, audit_job_id: this.auditJobId,
      gateway_status: this.gateway, ap: this.svc(true), dhcp: this.svc(true), nat: this.svc(true), dns: this.svc(true), doh: this.svc(true),
      client_count: this.gatewayOn() ? CLIENT_SEEDS.length : 0, rule_count: this.rules.length,
    };
  }
  private statePayload(over: {phase?: Phase}): V2StatePayload {
    const base = {
      phase: over.phase ?? (this.profile === 'idle' ? 'idle' : 'ready'),
      revision: this.revision, last_command_id: this.lastCommand,
      connectivity_configured: this.provisioning.configured,
      mqtt_discovery: this.provisioning.configured && this.provisioning.mqttMode !== 'automatic'
        ? 'manual' as const : this.discovery,
      peripherals: {oled: false, button: false}, capabilities: CAPABILITIES, error: null,
    };
    if (this.profile === 'idle') {
      return {...base, profile: 'idle', transport: {ble: 'connected', wifi: 'disconnected', mqtt: 'disconnected'}, module: {kind: 'idle'}};
    }
    if (this.profile === 'cebo') {
      return {...base, profile: 'cebo', transport: this.links, module: this.ceboModule()};
    }
    return {
      ...base, profile: 'sanitizador',
      transport: {ble: 'connected', wifi: this.upstream === 'connected' ? 'connected' : 'disconnected', mqtt: 'disconnected'},
      module: this.moduleState(),
    };
  }
  private stateMessage(over: {phase?: Phase} = {}): V2StateMessage {
    return this.envelope('state', `demo-state-${this.seq + 1}`, this.statePayload(over));
  }
  private metricsMessage(): V2MetricsMessage {
    const up = CLIENT_SEEDS.reduce((sum, _s, i) => sum + (i + 1) * 1200 * this.onTicks, 0);
    const down = CLIENT_SEEDS.reduce((sum, _s, i) => sum + (i + 1) * 9000 * this.onTicks, 0);
    return this.envelope('metrics', `demo-metrics-${this.seq + 1}`, {
      scope: 'sanitizador' as const, interval_ms: 2000,
      values: {clients: CLIENT_SEEDS.length, ipv4_upload_bytes: up, ipv4_download_bytes: down, dns_queries: this.dnsQueries,
        dns_blocked: this.dnsBlocked, dns_cache_hits: this.dnsCacheHits, dns_failures: this.dnsFailures, dns_latency_ms: this.dnsLatency},
    });
  }
  private recordEvent(payload: V2EventPayload): V2EventMessage {
    const event = this.envelope('event', `${this.bootId}-e${payload.journal_seq}`, payload);
    this.events.push(event);
    if (this.events.length > MAX_EVENTS) this.events.shift();
    return event;
  }
  private ack(commandId: string, outcome: {status: 'accepted'} | {status: 'applied'; result: V2AckResult | null} | {status: 'rejected'; error: V2ErrorCode}): V2AckMessage {
    const revision = this.revision;
    const payload: V2AckPayload = outcome.status === 'accepted'
      ? {command_id: commandId, status: 'accepted', revision, error: null, result: null}
      : outcome.status === 'applied'
        ? {command_id: commandId, status: 'applied', revision, error: null, result: outcome.result}
        : {command_id: commandId, status: 'rejected', revision, error: outcome.error, result: null};
    return this.envelope('ack', `demo-ack-${this.seq + 1}`, payload);
  }
  private reject(commandId: string, code: V2ErrorCode): V2AckMessage {
    return this.ack(commandId, {status: 'rejected', error: code});
  }
  private remember(id: string, fingerprint: string, ack: V2AckMessage): void {
    this.cache.set(id, {fingerprint, ack});
    if (this.cache.size > MAX_CACHE) {
      const first = this.cache.keys().next().value;
      if (first !== undefined) this.cache.delete(first);
    }
  }
}
