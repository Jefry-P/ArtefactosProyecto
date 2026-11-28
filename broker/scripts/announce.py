#!/usr/bin/env python3
"""Publish the LAN endpoint of a healthy Sentinel Mosquitto broker over DNS-SD."""
import argparse
from contextlib import ExitStack, contextmanager
from ipaddress import IPv4Address
import logging
import signal
import socket
from threading import Event
from time import monotonic
from uuid import uuid4

from paho.mqtt import client as mqtt
import psutil
from zeroconf import IPVersion, ServiceInfo, Zeroconf


SERVICE_TYPE = '_mqtt._tcp.local.'
RECORD_TTL = 15
CHECK_INTERVAL = 3
PROBE_TIMEOUT = 1


def lan_addresses():
    """Return current usable IPv4 addresses by active interface name."""
    interfaces = psutil.net_if_stats()
    result = {}
    for name, addresses in psutil.net_if_addrs().items():
        if name not in interfaces or not interfaces[name].isup:
            continue
        ipv4 = {IPv4Address(addr.address) for addr in addresses if addr.family == socket.AF_INET}
        usable = sorted(str(addr) for addr in ipv4 if not (
            addr.is_loopback or addr.is_link_local or addr.is_unspecified or addr.is_multicast
        ))
        if usable:
            result[name] = usable
    return result


def mqtt_ready(address, port):
    """Require a successful MQTT 5 CONNACK from the exact advertised endpoint."""
    ready = None

    def on_connect(client, userdata, flags, reason_code, properties):
        nonlocal ready
        ready = not reason_code.is_failure

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, protocol=mqtt.MQTTv5,
                         reconnect_on_failure=False)
    client.on_connect = on_connect
    client.connect_timeout = PROBE_TIMEOUT
    deadline = monotonic() + PROBE_TIMEOUT
    try:
        if client.connect(address, port, keepalive=5, bind_address=address) != mqtt.MQTT_ERR_SUCCESS:
            return False
        while ready is None:
            remaining = deadline - monotonic()
            if remaining <= 0 or client.loop(timeout=remaining) != mqtt.MQTT_ERR_SUCCESS:
                return False
        return ready
    except (OSError, ValueError):
        return False
    finally:
        client.disconnect()


def service_info(identity, address, port):
    return ServiceInfo(
        SERVICE_TYPE, f'Sentinel MQTT {identity}.{SERVICE_TYPE}',
        server=f'sentinel-mqtt-{identity}.local.', parsed_addresses=[address],
        port=port, properties={b'sentinel': b'1'},
        host_ttl=RECORD_TTL, other_ttl=RECORD_TTL,
    )


@contextmanager
def advertise(identity, address, port):
    info = service_info(identity, address, port)
    with Zeroconf(interfaces=[address], ip_version=IPVersion.V4Only) as responder:
        responder.register_service(info)
        logging.info('Anunciado %s → mqtt://%s:%d', info.name, address, port)
        try:
            yield
        finally:
            responder.unregister_service(info)
            logging.info('Retirado %s → mqtt://%s:%d', info.name, address, port)


def run(interface, port, stop):
    identity = uuid4().hex[:12]
    advertised_ip = None
    last_status = None

    def waiting(message):
        nonlocal last_status
        if message != last_status:
            logging.info(message)
            last_status = message

    with ExitStack() as registration:
        while not stop.is_set():
            try:
                addresses = lan_addresses().get(interface, [])
                address = addresses[0] if len(addresses) == 1 else None
                if advertised_ip != address:
                    registration.close()
                    advertised_ip = None
                if address is None:
                    waiting(f'Esperando una única IPv4 LAN activa en {interface}')
                elif not mqtt_ready(address, port):
                    registration.close()
                    advertised_ip = None
                    waiting(f'Esperando respuesta MQTT en {address}:{port}')
                elif advertised_ip is None and not stop.is_set():
                    registration.enter_context(advertise(identity, address, port))
                    advertised_ip = address
                    last_status = None
            except OSError as error:
                registration.close()
                advertised_ip = None
                waiting(f'Esperando que la interfaz {interface} esté disponible: {error}')
            stop.wait(CHECK_INTERVAL)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--interface', help='nombre de la interfaz LAN del host')
    mode.add_argument('--list-interfaces', action='store_true', help='mostrar las IPv4 LAN activas')
    parser.add_argument('--port', type=int, default=1883, help='puerto MQTT TCP publicado en el host')
    args = parser.parse_args()
    if not 1 <= args.port <= 65535:
        parser.error('--port debe estar entre 1 y 65535')
    if args.list_interfaces:
        for interface, addresses in lan_addresses().items():
            print(f'{interface}: {", ".join(addresses)}')
        return

    logging.basicConfig(level=logging.INFO, format='%(asctime)s %(message)s')
    stop = Event()

    def on_stop(signum, frame):
        stop.set()

    for signum in (signal.SIGINT, signal.SIGTERM):
        signal.signal(signum, on_stop)
    run(args.interface, args.port, stop)


if __name__ == '__main__':
    main()
