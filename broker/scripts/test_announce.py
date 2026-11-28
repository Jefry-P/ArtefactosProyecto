"""Regression checks for DNS-SD payload and advertisement lifetime."""
from contextlib import contextmanager
import socket
from threading import Event
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import announce


class AnnounceTest(unittest.TestCase):
    def test_only_active_lan_ipv4_is_eligible(self):
        def addr(ip, family=socket.AF_INET):
            return SimpleNamespace(address=ip, family=family)

        addrs = {
            'Wi-Fi': [addr('192.0.2.12'), addr('192.0.2.12'), addr('169.254.1.2'),
                      addr('127.0.0.1'), addr('0.0.0.0'), addr('224.0.0.251'),
                      addr('fe80::1', socket.AF_INET6)],
            'Ethernet': [addr('198.51.100.5')],
        }
        stats = {'Wi-Fi': SimpleNamespace(isup=True), 'Ethernet': SimpleNamespace(isup=False)}
        with patch('announce.psutil.net_if_stats', return_value=stats):
            with patch('announce.psutil.net_if_addrs', return_value=addrs):
                self.assertEqual(announce.lan_addresses(), {'Wi-Fi': ['192.0.2.12']})

    def test_records_advertise_mqtt_tcp_and_single_ipv4(self):
        info = announce.service_info('abc', '192.0.2.12', 31883)
        self.assertEqual(info.type, '_mqtt._tcp.local.')
        self.assertEqual(info.name, 'Sentinel MQTT abc._mqtt._tcp.local.')
        self.assertEqual(info.server, 'sentinel-mqtt-abc.local.')
        self.assertEqual(info.port, 31883)
        self.assertEqual(info.parsed_addresses(), ['192.0.2.12'])
        self.assertEqual(info.properties, {b'sentinel': b'1'})
        self.assertEqual(info.host_ttl, 15)
        self.assertEqual(info.other_ttl, 15)

    def test_open_tcp_socket_without_connack_does_not_qualify(self):
        with socket.socket() as server:
            server.bind(('127.0.0.1', 0))
            server.listen()
            self.assertFalse(announce.mqtt_ready('127.0.0.1', server.getsockname()[1]))

    def test_waits_for_mqtt_withdraws_on_loss_and_rebinds_on_dhcp(self):
        first = '192.0.2.12'
        second = '198.51.100.9'
        samples = [
            {}, {'Wi-Fi': [first, second]}, {'Wi-Fi': [first]}, {'Wi-Fi': [first]},
            {'Wi-Fi': [first]}, {'Wi-Fi': [first]}, {'Wi-Fi': [second]}, {'Wi-Fi': [second]},
        ]
        probe_results = iter([False, True, False, True, True, True])
        events = []
        identities = set()
        stop = Event()
        remaining_waits = iter(range(1, len(samples) + 1))

        def wait(timeout):
            if next(remaining_waits) == len(samples):
                stop.set()

        def probe(address, port):
            events.append(('probe', address, port))
            return next(probe_results)

        @contextmanager
        def advertise(identity, address, port):
            identities.add(identity)
            events.append(('add', address, port))
            try:
                yield
            finally:
                events.append(('remove', address, port))

        with patch('announce.lan_addresses', side_effect=samples), \
             patch('announce.mqtt_ready', side_effect=probe), \
             patch('announce.advertise', side_effect=advertise), \
             patch.object(stop, 'wait', side_effect=wait):
            announce.run('Wi-Fi', 31883, stop)

        self.assertEqual(events, [
            ('probe', first, 31883), ('probe', first, 31883), ('add', first, 31883),
            ('probe', first, 31883), ('remove', first, 31883),
            ('probe', first, 31883), ('add', first, 31883), ('remove', first, 31883),
            ('probe', second, 31883), ('add', second, 31883), ('probe', second, 31883),
            ('remove', second, 31883),
        ])
        self.assertEqual(len(identities), 1)


if __name__ == '__main__':
    unittest.main()
