// SPDX-License-Identifier: Apache-2.0

'use strict';
'require dom';
'require poll';
'require rpc';
'require view';

var callHwStatus = rpc.declare({
	object: 'luci.zx279131-hw',
	method: 'status',
	expect: {}
});

function formatBytes(bytes) {
	var v = Number(bytes) || 0;
	var units = [ 'B', 'KiB', 'MiB', 'GiB', 'TiB' ];
	var idx = 0;

	while (v >= 1024 && idx < units.length - 1) {
		v /= 1024;
		idx++;
	}

	if (idx === 0)
		return Math.round(v) + ' ' + units[idx];

	return v.toFixed(v >= 100 ? 1 : 2) + ' ' + units[idx];
}

function formatCount(num) {
	var v = Number(num) || 0;

	if (v >= 1000000000)
		return (v / 1000000000).toFixed(2) + 'G';
	if (v >= 1000000)
		return (v / 1000000).toFixed(1) + 'M';
	if (v >= 1000)
		return (v / 1000).toFixed(1) + 'K';

	return String(Math.round(v));
}

function formatMbps(mbps) {
	var v = Number(mbps);

	if (isNaN(v) || v < 0)
		return '0.00 Mbps';
	if (v >= 100)
		return v.toFixed(1) + ' Mbps';

	return v.toFixed(2) + ' Mbps';
}

function calcDbmFromRaw(raw) {
	if (raw == null || raw <= 0)
		return null;

	/* SFF-8472 optical power unit: 0.1 uW = 0.0001 mW */
	var mw = raw * 0.0001;

	if (mw <= 0)
		return null;

	return 10 * Math.log(mw) / Math.LN10;
}

function calcCpuPercent(prev, curr) {
	if (!prev || !curr)
		return null;

	var dt = curr.total - prev.total;
	var di = curr.idle - prev.idle;

	if (dt <= 0)
		return 0;

	var pct = ((dt - di) / dt) * 100;

	if (pct < 0)
		pct = 0;
	if (pct > 100)
		pct = 100;

	return Math.round(pct);
}

function calcRateMbps(prevBytes, currBytes, dtSec) {
	if (prevBytes == null || currBytes == null || !dtSec || dtSec <= 0)
		return 0;

	var diff = currBytes - prevBytes;

	if (diff < 0)
		return 0;

	return (diff * 8) / (dtSec * 1000000);
}

function calcPpRates(prevPp, currPp, dtSec) {
	if (!prevPp || !currPp || !dtSec || dtSec <= 0)
		return { up: 0, dn: 0, total: 0, exact: currPp ? currPp.has_dir_bytes === true : false };

	if (currPp.has_dir_bytes && prevPp.has_dir_bytes) {
		var up = calcRateMbps(prevPp.hw_bytes_up, currPp.hw_bytes_up, dtSec);
		var dn = calcRateMbps(prevPp.hw_bytes_dn, currPp.hw_bytes_dn, dtSec);
		return { up: up, dn: dn, total: up + dn, exact: true };
	}

	var total = calcRateMbps(prevPp.hw_bytes_total, currPp.hw_bytes_total, dtSec);
	var dUp = (currPp.cla_up_fwd || 0) - (prevPp.cla_up_fwd || 0);
	var dDn = (currPp.cla_dn_fwd || 0) - (prevPp.cla_dn_fwd || 0);

	if (dUp < 0)
		dUp = 0;
	if (dDn < 0)
		dDn = 0;

	var sumPkts = dUp + dDn;

	if (total > 0 && sumPkts > 0) {
		return {
			up: total * (dUp / sumPkts),
			dn: total * (dDn / sumPkts),
			total: total,
			exact: false
		};
	}

	return { up: 0, dn: 0, total: total, exact: false };
}

function formatPonMode(mode) {
	switch (mode) {
	case 'xgpon':
		return 'XG-PON 10G/2.5G';
	case 'xgspon':
		return 'XGS-PON 10G/10G';
	case 'gpon':
		return 'GPON 2.5G/1.25G';
	case 'epon-10g-10g':
		return '10G-EPON 10G/10G';
	case 'epon-10g-1g':
		return '10G-EPON 10G/1G';
	case 'epon-1g':
		return 'EPON 1G/1G';
	case 'none':
	case '':
		return _('Not active');
	default:
		return mode;
	}
}

function getOnuBadge(optical) {
	if (!optical || !optical.available)
		return { text: _('Unavailable'), cls: 'zx-hw-badge-muted' };

	if (!optical.optical_signal)
		return { text: _('No optical signal'), cls: 'zx-hw-badge-danger' };

	var stateName = optical.onu_state_name || '';

	if (!stateName && optical.onu_state) {
		var map = {
			1: 'O1',
			3: 'O2-3',
			4: 'O4',
			5: 'O5',
			6: 'O6',
			7: 'O7'
		};
		stateName = map[optical.onu_state] || ('O' + optical.onu_state);
	}

	if (stateName === 'O5' || optical.service_ready)
		return { text: _('O5 Online'), cls: 'zx-hw-badge-success' };

	if (stateName === 'O7')
		return { text: 'O7', cls: 'zx-hw-badge-danger' };

	if (stateName)
		return { text: stateName, cls: 'zx-hw-badge-warning' };

	return { text: _('Signal OK'), cls: 'zx-hw-badge-primary' };
}

function getOpticalMetrics(optical) {
	var rxDbm = null;
	var txDbm = null;
	var tempC = null;
	var voltV = null;

	if (optical && optical.diag_ok) {
		rxDbm = optical.rx_dbm != null ? optical.rx_dbm : calcDbmFromRaw(optical.rx_pwr_raw);
		txDbm = optical.tx_dbm != null ? optical.tx_dbm : calcDbmFromRaw(optical.tx_pwr_raw);
		tempC = optical.temp_c != null ? optical.temp_c :
			(optical.temp_raw != null ? optical.temp_raw / 256.0 : null);
		voltV = optical.voltage_v != null ? optical.voltage_v :
			(optical.voltage_raw != null ? optical.voltage_raw / 10000.0 : null);
	}

	return {
		rxDbm: rxDbm,
		txDbm: txDbm,
		tempC: tempC,
		voltV: voltV
	};
}

function rxBarPercent(rxDbm) {
	if (rxDbm == null)
		return 0;

	/* Map -30 dBm .. -8 dBm to 0 .. 100% */
	var pct = ((rxDbm - (-30)) / 22) * 100;

	if (pct < 4)
		pct = 4;
	if (pct > 100)
		pct = 100;

	return Math.round(pct);
}

function rxBarColorClass(rxDbm) {
	if (rxDbm == null)
		return 'zx-hw-fill-primary';
	if (rxDbm < -27 || rxDbm > -7)
		return 'zx-hw-fill-danger';
	if (rxDbm < -24 || rxDbm > -9)
		return 'zx-hw-fill-warning';

	return 'zx-hw-fill-success';
}

function renderKpiSection(data, prev, dtSec) {
	var cpu = data.cpu || {};
	var cores = Array.isArray(cpu.cores) ? cpu.cores : [];
	var prevCpu = prev ? (prev.cpu || {}) : null;
	var prevCoresMap = {};

	if (prevCpu && Array.isArray(prevCpu.cores)) {
		prevCpu.cores.forEach(function(c) {
			prevCoresMap[c.id] = c;
		});
	}

	var totalCpuPct = calcCpuPercent(prevCpu ? prevCpu.total : null, cpu.total);
	var coreRows = cores.map(function(core, idx) {
		var pct = calcCpuPercent(prevCoresMap[core.id], core);
		var barWidth = pct != null ? pct : 0;
		var barCls = idx % 2 === 0 ? 'zx-hw-fill-primary' : 'zx-hw-fill-success';

		if (barWidth >= 85)
			barCls = 'zx-hw-fill-danger';
		else if (barWidth >= 65)
			barCls = 'zx-hw-fill-warning';

		return E('div', { 'class': 'zx-hw-core-row zx-hw-mono' }, [
			E('span', { 'class': 'zx-hw-core-label' }, 'CPU' + core.id),
			E('div', { 'class': 'zx-hw-track' }, [
				E('div', { 'class': 'zx-hw-fill ' + barCls, 'style': 'width:' + barWidth + '%' })
			]),
			E('span', { 'class': 'zx-hw-core-pct' }, pct != null ? (pct + '%') : '--')
		]);
	});

	if (coreRows.length === 0) {
		coreRows.push(E('div', { 'class': 'zx-hw-muted' }, _('No CPU core data')));
	}

	var loadArr = Array.isArray(cpu.load) ? cpu.load : [ 0, 0, 0 ];
	var loadStr = 'load: ' +
		Number(loadArr[0] || 0).toFixed(2) + ' ' +
		Number(loadArr[1] || 0).toFixed(2) + ' ' +
		Number(loadArr[2] || 0).toFixed(2);

	var cpuCard = E('div', { 'class': 'zx-hw-card' }, [
		E('div', { 'class': 'zx-hw-card-top' }, [
			E('span', {}, _('SoC / CPU Load')),
			E('span', { 'class': 'zx-hw-mono' },
				totalCpuPct != null ? _('Total %d%%').format(totalCpuPct) : _('Sampling...'))
		]),
		E('div', { 'class': 'zx-hw-kpi-val' },
			(cpu.soc || 'ZX279131') + ' · ' + (cores.length || 2) + '× A53'),
		E('div', { 'class': 'zx-hw-core-list' }, coreRows),
		E('div', { 'class': 'zx-hw-muted zx-hw-mono' }, loadStr)
	]);

	/* Optical KPI card */
	var optical = data.optical || {};
	var optBadge = getOnuBadge(optical);
	var optM = getOpticalMetrics(optical);
	var optMain = (optM.rxDbm != null ? optM.rxDbm.toFixed(2) + ' dBm' : '-- dBm') +
		' · ' + (optM.tempC != null ? optM.tempC.toFixed(1) + ' °C' : '-- °C');
	var txStr = optM.txDbm != null ?
		((optM.txDbm >= 0 ? '+' : '') + optM.txDbm.toFixed(2) + ' dBm') : '-- dBm';
	var voltStr = optM.voltV != null ? (optM.voltV.toFixed(2) + ' V') : '-- V';

	var opticalCard = E('div', { 'class': 'zx-hw-card' }, [
		E('div', { 'class': 'zx-hw-card-top' }, [
			E('span', {}, _('RX Optical Power / Temp')),
			E('span', { 'class': 'zx-hw-badge ' + optBadge.cls }, optBadge.text)
		]),
		E('div', { 'class': 'zx-hw-kpi-val zx-hw-mono' }, optMain),
		E('div', { 'class': 'zx-hw-track' }, [
			E('div', {
				'class': 'zx-hw-fill ' + rxBarColorClass(optM.rxDbm),
				'style': 'width:' + rxBarPercent(optM.rxDbm) + '%'
			})
		]),
		E('div', { 'class': 'zx-hw-muted zx-hw-mono' }, 'TX ' + txStr + ' · ' + voltStr)
	]);

	/* PP Hardware Offload KPI card */
	var pp = data.pp || {};
	var prevPp = prev ? (prev.pp || null) : null;
	var ppRates = calcPpRates(prevPp, pp, dtSec);
	var ppBadgeText = !pp.available ? _('Unavailable') :
		(pp.enabled && pp.hw_cla_active ? _('CLA Active') :
			(pp.enabled ? _('Enabled') : _('Disabled')));
	var ppBadgeCls = !pp.available ? 'zx-hw-badge-muted' :
		(pp.enabled && pp.hw_cla_active ? 'zx-hw-badge-primary' : 'zx-hw-badge-warning');
	var ppCap = (pp.flows_ext_max || 0) + 1024;
	var ppBarPct = pp.available && pp.flows_active > 0 ?
		Math.min(100, Math.max(4, Math.round((pp.flows_active / ppCap) * 100))) : 0;
	var ppTotalFooter = !pp.available ?
		_('Requires debugfs zx279131-pp') :
		(pp.has_dir_bytes ?
			_('Total ↓ %s · ↑ %s').format(
				formatBytes(pp.hw_bytes_dn || 0),
				formatBytes(pp.hw_bytes_up || 0)
			) :
			_('Total offloaded: %s').format(formatBytes(pp.hw_bytes_total || 0)));

	var ppCard = E('div', { 'class': 'zx-hw-card' }, [
		E('div', { 'class': 'zx-hw-card-top' }, [
			E('span', {}, _('PP Hardware Flow Offload')),
			E('span', { 'class': 'zx-hw-badge ' + ppBadgeCls }, ppBadgeText)
		]),
		E('div', { 'class': 'zx-hw-kpi-val zx-hw-mono' },
			pp.available ?
				_('%d flows').format(pp.flows_active || 0) :
				_('Not detected')),
		pp.available ? E('div', { 'class': 'zx-hw-dir-row zx-hw-mono' }, [
			E('span', { 'class': 'zx-hw-dir-item' }, [
				E('span', { 'class': 'zx-hw-rx-label' }, '↓ ' + _('DN')),
				E('strong', {}, formatMbps(ppRates.dn))
			]),
			E('span', { 'class': 'zx-hw-dir-item' }, [
				E('span', { 'class': 'zx-hw-tx-label' }, '↑ ' + _('UP')),
				E('strong', {}, formatMbps(ppRates.up))
			])
		]) : E('div', { 'class': 'zx-hw-muted' }, '--'),
		E('div', { 'class': 'zx-hw-track' }, [
			E('div', {
				'class': 'zx-hw-fill zx-hw-fill-primary',
				'style': 'width:' + ppBarPct + '%'
			})
		]),
		E('div', { 'class': 'zx-hw-muted zx-hw-mono' }, ppTotalFooter)
	]);

	/* Memory KPI card */
	var mem = data.memory || {};
	var totalKb = mem.total_kb || 0;
	var availKb = mem.available_kb || 0;
	var usedKb = totalKb > availKb ? (totalKb - availKb) : 0;
	var memPct = totalKb > 0 ? Math.round((usedKb / totalKb) * 100) : 0;
	var memBarCls = memPct >= 85 ? 'zx-hw-fill-danger' :
		(memPct >= 70 ? 'zx-hw-fill-warning' : 'zx-hw-fill-primary');
	var ddrLabel = mem.ddr_mb ? (_('Physical Memory (%d MB)').format(mem.ddr_mb)) : _('Physical Memory');

	var memCard = E('div', { 'class': 'zx-hw-card' }, [
		E('div', { 'class': 'zx-hw-card-top' }, [
			E('span', {}, ddrLabel),
			E('span', { 'class': 'zx-hw-mono' }, memPct + '%')
		]),
		E('div', { 'class': 'zx-hw-kpi-val zx-hw-mono' },
			Math.round(usedKb / 1024) + ' / ' + Math.round(totalKb / 1024) + ' MiB'),
		E('div', { 'class': 'zx-hw-track' }, [
			E('div', {
				'class': 'zx-hw-fill ' + memBarCls,
				'style': 'width:' + memPct + '%'
			})
		]),
		E('div', { 'class': 'zx-hw-muted zx-hw-mono' },
			_('Reserved %d MiB · Free %d MiB').format(
				mem.reserved_mb || 0,
				Math.round(availKb / 1024)
			))
	]);

	return E('section', { 'class': 'zx-hw-kpi-grid' }, [
		cpuCard, opticalCard, ppCard, memCard
	]);
}

function renderPortsAndPpSection(data, prev, dtSec, detailsOpen) {
	var ports = Array.isArray(data.ports) ? data.ports : [];
	var optical = data.optical || {};
	var pp = data.pp || {};
	var prevPp = prev ? (prev.pp || null) : null;
	var prevPortsMap = {};

	if (prev && Array.isArray(prev.ports)) {
		prev.ports.forEach(function(p) {
			prevPortsMap[p.name] = p;
		});
	}

	var portCards = ports.map(function(port) {
		var prevPort = prevPortsMap[port.name];
		var rxMbps = calcRateMbps(prevPort ? prevPort.rx_bytes : null, port.rx_bytes, dtSec);
		var txMbps = calcRateMbps(prevPort ? prevPort.tx_bytes : null, port.tx_bytes, dtSec);
		var isPon = port.is_pon === true;
		var isUp = isPon ? (port.carrier || optical.optical_signal || port.operstate === 'up') :
			(port.carrier || port.operstate === 'up');

		var cardCls = 'zx-hw-port';
		var badgeText = _('Disconnected');
		var badgeCls = 'zx-hw-badge-muted';
		var dotCls = 'zx-hw-dot-muted';
		var linkText = _('No carrier');

		if (isPon) {
			cardCls += isUp ? ' zx-hw-port-pon' : ' zx-hw-port-down';
			badgeText = _('Optical');
			badgeCls = isUp ? 'zx-hw-badge-primary' : 'zx-hw-badge-muted';
			dotCls = isUp ? 'zx-hw-dot-primary' : 'zx-hw-dot-muted';
			linkText = formatPonMode(optical.active_mode || optical.configured_mode);
		} else if (isUp) {
			cardCls += ' zx-hw-port-up';
			var spd = port.speed > 0 ? port.speed : 0;
			var duplexLabel = port.duplex === 'half' ? _('Half') : _('Full');

			if (spd >= 1000) {
				badgeText = spd + 'M';
				badgeCls = 'zx-hw-badge-success';
				dotCls = 'zx-hw-dot-success';
			} else if (spd > 0) {
				badgeText = spd + 'M';
				badgeCls = 'zx-hw-badge-warning';
				dotCls = 'zx-hw-dot-warning';
			} else {
				badgeText = _('Up');
				badgeCls = 'zx-hw-badge-success';
				dotCls = 'zx-hw-dot-success';
			}

			linkText = spd > 0 ? (spd + 'M ' + duplexLabel) : _('Link Up');
		} else {
			cardCls += ' zx-hw-port-down';
		}

		return E('div', { 'class': cardCls }, [
			E('div', { 'class': 'zx-hw-port-head' }, [
				E('span', { 'class': 'zx-hw-port-name zx-hw-mono' }, port.name.toUpperCase()),
				E('span', { 'class': 'zx-hw-badge ' + badgeCls }, badgeText)
			]),
			E('div', { 'class': 'zx-hw-port-link' }, [
				E('span', { 'class': 'zx-hw-dot ' + dotCls }),
				E('span', {}, linkText)
			]),
			E('div', { 'class': 'zx-hw-rate-box zx-hw-mono' }, [
				E('div', { 'class': 'zx-hw-rate-row' }, [
					E('span', { 'class': isUp ? 'zx-hw-rx-label' : 'zx-hw-muted' }, '↓ ' + _('RX')),
					E('strong', {}, formatMbps(isUp ? rxMbps : 0))
				]),
				E('div', { 'class': 'zx-hw-rate-row' }, [
					E('span', { 'class': isUp ? 'zx-hw-tx-label' : 'zx-hw-muted' }, '↑ ' + _('TX')),
					E('strong', {}, formatMbps(isUp ? txMbps : 0))
				])
			]),
			E('div', { 'class': 'zx-hw-muted zx-hw-mono' }, [
				E('div', {}, _('Total RX') + ': ' + formatBytes(port.rx_bytes)),
				E('div', {}, _('Total TX') + ': ' + formatBytes(port.tx_bytes))
			])
		]);
	});

	if (portCards.length === 0) {
		portCards.push(E('div', { 'class': 'zx-hw-muted' }, _('No physical Ethernet/PON interfaces found.')));
	}

	/* PP Hardware Offload Details */
	var ppRates = calcPpRates(prevPp, pp, dtSec);

	var ppBox;

	if (!pp.available) {
		ppBox = E('div', { 'class': 'zx-hw-pp-box' }, [
			E('div', { 'class': 'zx-hw-pp-head' }, [
				E('span', { 'class': 'zx-hw-pp-title' },
					_('PP Hardware Flow Offload (CLA + UOPC / DOPC + Wi-Fi IDM)')),
				E('span', { 'class': 'zx-hw-badge zx-hw-badge-muted' }, _('Unavailable'))
			]),
			E('div', { 'class': 'zx-hw-muted' },
				_('Cannot read /sys/kernel/debug/zx279131-pp/offload. Make sure debugfs is mounted and zx279131_eth is loaded.'))
		]);
	} else {
		var flowSummary = pp.ext_ddr_enabled && pp.flows_ext_max > 0 ?
			_('%d flows (SRAM %d + DDR %d / %d)').format(
				pp.flows_active, pp.flows_sram, pp.flows_ext, pp.flows_ext_max
			) :
			_('%d flows (SRAM %d)').format(pp.flows_active, pp.flows_sram);

		var wifiSlots = Array.isArray(pp.wifi_slots) ? pp.wifi_slots : [];
		var slotRows = wifiSlots.length > 0 ? wifiSlots.map(function(ws) {
			return E('tr', {}, [
				E('td', {}, '[' + ws.slot + ']'),
				E('td', {}, ws.name),
				E('td', {}, ws.port + ' / ' + ws.essid),
				E('td', {}, ws.indr_bound ? _('Bound') : _('Unbound')),
				E('td', {}, ws.hook ? _('Registered') : _('Inactive'))
			]);
		}) : [
			E('tr', {}, [
				E('td', { 'colspan': '5', 'class': 'zx-hw-muted' }, _('No Wi-Fi IDM slots currently bound.'))
			])
		];

		var detailsAttrs = {
			'class': 'zx-hw-details',
			'data-zxhw-details': 'wifi-slots'
		};

		if (detailsOpen)
			detailsAttrs.open = 'open';

		ppBox = E('div', { 'class': 'zx-hw-pp-box' }, [
			E('div', { 'class': 'zx-hw-pp-head' }, [
				E('span', { 'class': 'zx-hw-pp-title' },
					_('PP Hardware Flow Offload (CLA + UOPC / DOPC + Wi-Fi IDM)')),
				E('div', { 'class': 'zx-hw-pp-badges' }, [
					E('span', {
						'class': 'zx-hw-badge ' + (pp.enabled && pp.hw_cla_active ?
							'zx-hw-badge-success' : 'zx-hw-badge-warning')
					}, 'HW CLA: ' + (pp.enabled && pp.hw_cla_active ? _('Running') : _('Idle'))),
					E('span', {
						'class': 'zx-hw-badge ' + (pp.ext_ddr_enabled ?
							'zx-hw-badge-primary' : 'zx-hw-badge-muted')
					}, _('Ext DDR Table') + ': ' + (pp.ext_ddr_enabled ? _('On') : _('Off'))),
					E('span', {
						'class': 'zx-hw-badge ' + (pp.idm_ready ?
							'zx-hw-badge-success' : 'zx-hw-badge-muted')
					}, 'Wi-Fi IDM: ' + (pp.idm_ready ? _('Ready') : _('Off')))
				])
			]),
			E('div', { 'class': 'zx-hw-pp-grid' }, [
				E('div', { 'class': 'zx-hw-pp-card' }, [
					E('div', { 'class': 'zx-hw-muted' }, _('Active Flow Entries (SRAM / Ext DDR)')),
					E('div', { 'class': 'zx-hw-pp-val zx-hw-mono' }, flowSummary),
					E('div', { 'class': 'zx-hw-muted zx-hw-mono' },
						_('Added %s · Deleted %s · Failed %s').format(
							formatCount(pp.flows_added),
							formatCount(pp.flows_deleted),
							formatCount(pp.flows_failed)
						))
				]),
				E('div', { 'class': 'zx-hw-pp-card' }, [
					E('div', { 'class': 'zx-hw-muted' }, _('CLA Hardware Forwarding (UP / DN)')),
					E('div', { 'class': 'zx-hw-dir-row zx-hw-mono' }, [
						E('span', { 'class': 'zx-hw-dir-item' }, [
							E('span', { 'class': 'zx-hw-rx-label' }, '↓ ' + _('DN')),
							E('strong', {}, formatMbps(ppRates.dn))
						]),
						E('span', { 'class': 'zx-hw-muted' },
							formatCount(pp.cla_dn_fwd) + ' ' + _('pkts'))
					]),
					E('div', { 'class': 'zx-hw-dir-row zx-hw-mono' }, [
						E('span', { 'class': 'zx-hw-dir-item' }, [
							E('span', { 'class': 'zx-hw-tx-label' }, '↑ ' + _('UP')),
							E('strong', {}, formatMbps(ppRates.up))
						]),
						E('span', { 'class': 'zx-hw-muted' },
							formatCount(pp.cla_up_fwd) + ' ' + _('pkts'))
					]),
					E('div', { 'class': 'zx-hw-muted zx-hw-mono' },
						_('Drops: UP %s / DN %s').format(
							formatCount(pp.cla_up_drop),
							formatCount(pp.cla_dn_drop)
						))
				]),
				E('div', { 'class': 'zx-hw-pp-card' }, [
					E('div', { 'class': 'zx-hw-muted' }, _('Wi-Fi IDM Offload & BMU Buffer')),
					E('div', { 'class': 'zx-hw-pp-val zx-hw-mono' },
						_('UP Wi-Fi flows: %d · BMU free: %s').format(
							pp.up_wifi_flows || 0,
							pp.bmu_free0 || '--'
						)),
					E('div', { 'class': 'zx-hw-muted zx-hw-mono' },
						_('IDM RX %s · TX %s pkts · Drops %s').format(
							formatCount(pp.idm_rx_pkts),
							formatCount(pp.idm_tx_pkts),
							formatCount((pp.idm_rx_drops || 0) + (pp.idm_tx_drops || 0))
						))
				])
			]),
			E('details', detailsAttrs, [
				E('summary', {}, _('Expand PP hardware slots & Wi-Fi IDM bindings')),
				E('div', { 'class': 'zx-hw-table-wrap' }, [
					E('table', { 'class': 'zx-hw-table zx-hw-mono' }, [
						E('thead', {}, [
							E('tr', {}, [
								E('th', {}, _('Wi-Fi Slot')),
								E('th', {}, _('Interface')),
								E('th', {}, _('PP Port / ESSID')),
								E('th', {}, _('Indr Binding')),
								E('th', {}, _('Ingress Hook'))
							])
						]),
						E('tbody', {}, slotRows)
					])
				])
			])
		]);
	}

	return E('section', { 'class': 'zx-hw-panel' }, [
		E('div', { 'class': 'zx-hw-panel-head' }, [
			E('h3', {}, _('Physical Network Interfaces & PP Hardware Acceleration')),
			E('span', { 'class': 'zx-hw-muted zx-hw-mono' }, 'zx279131_eth (PP + Switch + SMAC + GEPHY)')
		]),
		E('div', { 'class': 'zx-hw-panel-body' }, [
			E('div', { 'class': 'zx-hw-ports-grid' }, portCards),
			ppBox
		])
	]);
}

return view.extend({
	load: function() {
		return callHwStatus();
	},

	render: function(initialData) {
		var self = this;

		/* Load stylesheet once */
		if (!document.getElementById('zx279131-hw-css')) {
			var link = document.createElement('link');
			link.id = 'zx279131-hw-css';
			link.rel = 'stylesheet';
			link.href = L.resource('view/zx279131-hw/status.css');
			document.head.appendChild(link);
		}

		this.prevData = null;
		this.currData = initialData || {};
		this.polling = true;

		var contentBox = E('div', { 'id': 'zx279131-hw-content' });
		var pollDot = E('span', { 'class': 'zx-hw-dot zx-hw-dot-success' });
		var pollLabel = E('span', {}, _('Auto refresh: On (3s)'));

		var updateView = function(nextData) {
			var detailsEl = contentBox.querySelector('details[data-zxhw-details]');
			var detailsOpen = detailsEl ? detailsEl.open === true : false;
			var prev = self.currData;
			var dtSec = 0;

			if (prev && prev.uptime != null && nextData && nextData.uptime != null)
				dtSec = nextData.uptime - prev.uptime;

			self.prevData = prev;
			self.currData = nextData || {};

			dom.content(contentBox, [
				renderKpiSection(self.currData, self.prevData, dtSec),
				renderPortsAndPpSection(self.currData, self.prevData, dtSec, detailsOpen)
			]);
		};

		var doRefresh = function() {
			return callHwStatus().then(function(nextData) {
				updateView(nextData);
			});
		};

		var pollBtn = E('button', {
			'type': 'button',
			'class': 'zx-hw-btn',
			'click': function() {
				self.polling = !self.polling;
				pollDot.className = 'zx-hw-dot ' +
					(self.polling ? 'zx-hw-dot-success' : 'zx-hw-dot-muted');
				dom.content(pollLabel, self.polling ?
					_('Auto refresh: On (3s)') : _('Auto refresh: Paused'));
			}
		}, [ pollDot, pollLabel ]);

		var refreshBtn = E('button', {
			'type': 'button',
			'class': 'zx-hw-btn zx-hw-btn-primary',
			'click': function() {
				doRefresh();
			}
		}, _('Refresh now'));

		var boardModel = (this.currData.cpu && this.currData.cpu.model) ?
			this.currData.cpu.model : 'ZTE ZX279131';

		/* Initial render */
		dom.content(contentBox, [
			renderKpiSection(this.currData, null, 0),
			renderPortsAndPpSection(this.currData, null, 0, false)
		]);

		/* Quick follow-up sample so CPU0/CPU1 % and Mbps populate right away */
		window.setTimeout(function() {
			if (self.polling)
				doRefresh();
		}, 900);

		poll.add(function() {
			if (!self.polling)
				return Promise.resolve();
			return doRefresh();
		}, 3);

		return E('div', { 'class': 'zx-hw-root' }, [
			E('div', { 'class': 'zx-hw-header' }, [
				E('div', { 'class': 'zx-hw-title-wrap' }, [
					E('div', { 'class': 'zx-hw-logo' }, 'ZX'),
					E('div', {}, [
						E('h2', {}, _('ZX279131 Hardware Status')),
						E('div', { 'class': 'zx-hw-subtitle' }, boardModel)
					])
				]),
				E('div', { 'class': 'zx-hw-controls' }, [ pollBtn, refreshBtn ])
			]),
			contentBox
		]);
	},

	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
