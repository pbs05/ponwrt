// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require view';
'require dom';
'require airoha-qos.common as q';
'require airoha-qos.npu_hook as npuHook';

function fmtNum(n) {
	if (n == null || !isFinite(Number(n)))
		return '—';
	return Number(n).toLocaleString();
}

function makeTable(headers, rows, emptyText) {
	if (!rows.length) {
		return E('p', { class: 'aq-note' }, [emptyText]);
	}
	return E('div', { class: 'aq-table-wrap' }, [
		E('table', { class: 'aq-table' }, [
			E('thead', {}, [
				E('tr', {}, headers.map(function(h) { return E('th', {}, [h]); }))
			]),
			E('tbody', {}, rows)
		])
	]);
}

function renderLiveVpn(container, data) {
	var vpn = (data && data.vpn) || {};
	var kmods = vpn.kmods || [];
	var tools = vpn.tools || [];
	var ifaces = vpn.interfaces || [];
	var crypto = vpn.crypto || {};
	var hw = crypto.hw || {};
	var ktls = crypto.ktls || {};
	var trng = crypto.trng || {};

	var kmodReady = kmods.filter(function(m) { return m.loaded; }).length;
	var toolReady = tools.filter(function(t) { return t.present; }).length;
	var upIfaces = ifaces.filter(function(i) { return i.up; }).length;
	var xl2tpd = tools.filter(function(t) { return t.name === 'xl2tpd'; })[0];

	var envRows = [];
	kmods.forEach(function(m) {
		envRows.push(E('tr', {}, [
			E('td', { class: 'aq-mono' }, [m.name]),
			E('td', {}, [_('Kernel Module')]),
			E('td', {}, [m.loaded ? q.badge(_('Loaded (ref %d)').format(m.refcnt), 'good') : q.badge(_('Not loaded'), 'warn')]),
			E('td', { class: 'aq-wrap' }, [m.role ? _(m.role) : '—'])
		]));
	});
	tools.forEach(function(t) {
		var statusBadge;
		if (!t.present)
			statusBadge = q.badge(_('Missing'), 'danger');
		else if (t.running === true)
			statusBadge = q.badge(_('Ready · Running'), 'good');
		else if (t.running === false)
			statusBadge = q.badge(_('Installed · Standby'), 'good');
		else
			statusBadge = q.badge(_('Installed'), 'good');
		envRows.push(E('tr', {}, [
			E('td', { class: 'aq-mono' }, [t.name]),
			E('td', {}, [_('Userspace Daemon / Tool')]),
			E('td', {}, [statusBadge]),
			E('td', { class: 'aq-wrap' }, [(t.role ? _(t.role) : '') + (t.path ? (' (' + t.path + ')') : '')])
		]));
	});

	var ifaceRows = ifaces.map(function(i) {
		return E('tr', {}, [
			E('td', {}, [i.name]),
			E('td', {}, [String(i.proto || '').toUpperCase()]),
			E('td', { class: 'aq-mono' }, [i.server || '—']),
			E('td', { class: 'aq-mono' }, [i.netdev || '—']),
			E('td', {}, [
				i.disabled ? q.badge(_('Disabled'), '') :
				i.up ? q.badge(_('Connected (%s)').format(i.operstate), 'good') : q.badge(_('Disconnected'), 'warn')
			])
		]);
	});

	var algos = crypto.algos || [];
	var bestByAlgo = {};
	algos.forEach(function(a) {
		if (a.selftest === 'passed' && (bestByAlgo[a.name] == null || a.priority > bestByAlgo[a.name]))
			bestByAlgo[a.name] = a.priority;
	});
	var cryptoRows = algos.map(function(a) {
		var isDefault = a.selftest === 'passed' && bestByAlgo[a.name] === a.priority;
		return E('tr', {}, [
			E('td', { class: 'aq-mono' }, [a.name]),
			E('td', { class: 'aq-mono' }, [a.driver]),
			E('td', {}, [a.hw_engine ? q.badge(_('EIP-93 HW Engine'), 'good') : q.badge(_('ARMv8 NEON-BS / CE'), '')]),
			E('td', { class: 'aq-mono' }, [String(a.priority)]),
			E('td', {}, [
				a.selftest === 'passed'
					? q.badge(isDefault ? _('Passed · Kernel Default') : _('Passed · Fallback'), isDefault ? 'good' : '')
					: q.badge(a.selftest || _('unknown'), 'warn')
			])
		]);
	});

	var hwReady = hw.kat === 'pass' || hw.available || (algos.some(function(a) { return a.hw_engine && a.selftest === 'passed'; }));
	var encOps = hw.enc_ops != null ? hw.enc_ops : hw.ops_enc;
	var decOps = hw.dec_ops != null ? hw.dec_ops : hw.ops_dec;
	var opsText = (encOps != null || decOps != null)
		? _('Enc %s · Dec %s').format(fmtNum(encOps || 0), fmtNum(decOps || 0))
		: _('SG %s · Bounce %s').format(fmtNum(hw.ops_sg || 0), fmtNum(hw.ops_bounce || 0));
	var timeouts = hw.timeouts != null ? Number(hw.timeouts) : 0;

	dom.content(container, [
		q.guideCard(_('AN7581 EIP-93 Hardware Crypto Engine & VPN Stack'), [
			_('1. Airoha EIP-93 (1fb70000.crypto) accelerates kernel skcipher algorithms (cbc/ctr/ecb(aes) at priority 1500) with automatic ARMv8 NEON-BS / CE fallback.'),
			_('2. Monitor live KAT status, encrypt/decrypt operation counters, timeouts, and /proc/crypto priority selection without synthetic offload switches.'),
			_('3. Manage WireGuard, IPsec, L2TP, or PPTP interfaces under Network → Interfaces; tunnel kernel modules and userspace daemons are verified below.')
		]),
		E('div', { class: 'aq-grid' }, [
			q.card(
				_('Airoha EIP-93 Crypto Engine (1fb70000.crypto)'),
				q.badge(hwReady ? (hw.kat === 'pass' ? _('KAT Pass · Ready') : _('HW Active')) : _('Unavailable'), hwReady ? 'good' : 'warn'),
				[
					E('div', { class: 'aq-kpi' }, [
						(crypto.clk_mhz != null ? (crypto.clk_mhz + ' MHz') : (hw.rev || _('Active'))) +
						' · IRQ ' + fmtNum(crypto.irqs || 0)
					]),
					E('p', { class: 'aq-note' }, [
						_('KAT: %s · %s · Timeouts: %s').format(
							hw.kat || (hwReady ? _('pass') : '—'),
							opsText,
							fmtNum(timeouts)
						)
					])
				]
			),
			q.card(
				_('Kernel TLS (kTLS) & Hardware TRNG'),
				q.badge(
					(ktls.available || trng.available)
						? ((ktls.available ? 'kTLS' : '') + (ktls.available && trng.available ? ' · ' : '') + (trng.available ? 'TRNG' : ''))
						: _('Unavailable'),
					(ktls.available || trng.available) ? 'good' : 'warn'
				),
				[
					E('div', { class: 'aq-kpi' }, [
						(trng.current || _('No HW TRNG')) + (trng.quality != null ? (' (q=' + trng.quality + ')') : '')
					]),
					E('p', { class: 'aq-note' }, [
						_('kTLS: %s · GHASH: %s · TRNG IRQs: %s').format(
							ktls.available
								? ('rx_inplace=' + (ktls.rx_inplace === true ? 'Y' : (ktls.rx_inplace === false ? 'N' : '—')) +
								   ', TX/RX ' + fmtNum(ktls.tx_sw || 0) + '/' + fmtNum(ktls.rx_sw || 0))
								: _('Not loaded'),
							crypto.ghash_4x_neon ? _('4x ARMv8 NEON') : _('Default'),
							fmtNum(trng.irqs || 0)
						)
					])
				]
			),
			q.card(
				_('Kernel Modules & Userspace Daemons'),
				(kmodReady === kmods.length && toolReady === tools.length && (kmods.length + tools.length) > 0)
					? q.badge(_('All Ready'), 'good')
					: q.badge(_('Check Status'), 'warn'),
				[
					E('div', { class: 'aq-kpi' }, [
						_('Modules %d / %d · Tools %d / %d').format(kmodReady, kmods.length, toolReady, tools.length)
					]),
					E('p', { class: 'aq-note' }, [
						_('xl2tpd: %s').format(!xl2tpd || !xl2tpd.present ? _('Not installed') : (xl2tpd.running ? _('Running') : _('Installed (standby)')))
					])
				]
			),
			q.card(
				_('Active VPN Interfaces'),
				upIfaces > 0 ? q.badge(_('%d online').format(upIfaces), 'good')
					: (ifaces.length > 0 ? q.badge(_('Disconnected'), 'warn') : q.badge(_('None configured'), '')),
				[
					E('div', { class: 'aq-kpi' }, [
						ifaces.length > 0 ? _('%d / %d connected').format(upIfaces, ifaces.length) : _('0 interfaces')
					]),
					E('p', { class: 'aq-note' }, [
						_('Manage tunnels in'), ' ',
						E('a', { href: L.url('admin/network/network') }, [_('Network → Interfaces')])
					])
				]
			)
		]),
		q.card(
			_('Configured VPN Interfaces'),
			ifaces.length ? q.badge(_('%d interfaces').format(ifaces.length), 'good') : q.badge(_('Not configured'), ''),
			[
				makeTable(
					[_('Interface'), _('Protocol'), _('Peer Server'), _('System Netdev'), _('Status')],
					ifaceRows,
					_('No L2TP or PPTP interfaces configured in /etc/config/network yet.')
				)
			]
		),
		q.card(
			_('VPN Kernel Modules & Userspace Daemons'),
			q.badge(_('Live Check'), ''),
			[
				makeTable(
					[_('Component'), _('Category'), _('Status'), _('Description / Path')],
					envRows,
					_('Unable to read module and daemon status.')
				)
			]
		),
		q.card(
			_('Hardware skcipher Priority Table (/proc/crypto)'),
			q.badge('/proc/crypto', ''),
			[
				makeTable(
					[_('Algorithm'), _('Driver'), _('Execution Unit'), _('Priority'), _('Self-Test & Selection')],
					cryptoRows,
					_('Unable to read /proc/crypto algorithm list.')
				)
			]
		)
	]);
}

return view.extend({
	handleSaveApply: null,
	handleSave: null,
	handleReset: null,

	render: function() {
		var liveMount = E('div');
		var npuMount = E('div');
		var refreshNpu = npuHook.mount(npuMount, [ 'tunnel', 'tunnel_decap' ], _('OpenNPU Coprocessor Tunnel / IPsec Offload'), false);
		var combinedLive = E('div', {}, [ liveMount, npuMount ]);

		return q.setupLivePage(
			_('Crypto, VPN & Hardware TRNG'),
			_('Live telemetry for Airoha EIP-93 (1fb70000.crypto), kTLS in-place RX, 4x NEON GHASH, Hardware TRNG (1faa1000.rng), and active VPN tunnel interfaces.'),
			combinedLive,
			function(next) {
				renderLiveVpn(liveMount, next);
				refreshNpu();
			},
			null,
			{ hideApply: true, statusScope: 'vpn' }
		);
	}
});
