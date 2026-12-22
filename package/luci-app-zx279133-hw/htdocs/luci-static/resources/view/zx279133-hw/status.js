// SPDX-License-Identifier: Apache-2.0

'use strict';
'require dom';
'require poll';
'require rpc';
'require view';

var callHwStatus = rpc.declare({
	object: 'luci.zx279133-hw',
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

function formatPps(pps) {
	var v = Number(pps) || 0;

	if (v >= 1000000)
		return (v / 1000000).toFixed(2) + ' Mpps';
	if (v >= 1000)
		return (v / 1000).toFixed(1) + ' Kpps';

	return Math.round(v) + ' pps';
}

function formatCpuFreq(mhz) {
	var v = Number(mhz) || 1100;

	if (v >= 1000)
		return (v / 1000).toFixed(v % 1000 === 0 ? 0 : 1) + 'GHz';

	return v + 'MHz';
}

function calcNpuCoreMetrics(prevCore, currCore, dtSec, clkMhz) {
	if (!prevCore || !currCore || !dtSec || dtSec <= 0) {
		return {
			pct: null,
			pps: 0,
			hitPps: 0,
			lookupPps: 0
		};
	}

	var dIn = Math.max(0, (currCore.in_pkts || 0) - (prevCore.in_pkts || 0));
	var dOut = Math.max(0, (currCore.out_pkts || 0) - (prevCore.out_pkts || 0));
	var dPkts = Math.max(dIn, dOut);
	var dIkey = Math.max(0, (currCore.ikey_req || 0) - (prevCore.ikey_req || 0));
	var dHit = Math.max(0, (currCore.hit_pkts || 0) - (prevCore.hit_pkts || 0));

	var pps = dPkts / dtSec;
	var hitPps = dHit / dtSec;
	var lookupPps = dIkey / dtSec;

	var estCycles = pps * 1200 + lookupPps * 450 + hitPps * 1350;
	var rawPct = (estCycles / ((clkMhz || 1000) * 1000000)) * 100;

	if ((currCore.busy_now || hitPps >= 100 || pps >= 250) && rawPct < 1)
		rawPct = 1;
	if (rawPct < 0)
		rawPct = 0;
	if (rawPct > 100)
		rawPct = 100;

	return {
		pct: Math.round(rawPct),
		pps: pps,
		hitPps: hitPps,
		lookupPps: lookupPps
	};
}

function calcWoeCoreMetrics(prevEng, currEng, dtSec) {
	if (!prevEng || !currEng || !dtSec || dtSec <= 0) {
		return {
			pct: null,
			pps: 0
		};
	}

	var dHw = Math.max(0, (currEng.hw_tx_done || 0) - (prevEng.hw_tx_done || 0));
	var pps = dHw / dtSec;
	var cap = (currEng.id === 0) ? 45000 : 150000;
	var rawPct = (pps / cap) * 100;

	if (pps >= 50 && rawPct < 1)
		rawPct = 1;
	if (rawPct < 0)
		rawPct = 0;
	if (rawPct > 100)
		rawPct = 100;

	return {
		pct: Math.round(rawPct),
		pps: pps
	};
}

function coreFillClass(pct, idx) {
	if (pct >= 85)
		return 'zx133-hw-fill-danger';
	if (pct >= 65)
		return 'zx133-hw-fill-warning';

	return idx % 2 === 0 ? 'zx133-hw-fill-primary' : 'zx133-hw-fill-success';
}

function formatMbps(mbps) {
	var v = Number(mbps);

	if (isNaN(v) || v < 0)
		return '0.00 Mbps';
	if (v >= 1000)
		return v.toFixed(0) + ' Mbps';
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

function calcNpRates(prevNp, currNp, dtSec) {
	if (!prevNp || !currNp || !dtSec || dtSec <= 0)
		return { up: 0, dn: 0, lan: 0, total: 0 };

	return {
		up: calcRateMbps(prevNp.hw_bytes_up, currNp.hw_bytes_up, dtSec),
		dn: calcRateMbps(prevNp.hw_bytes_dn, currNp.hw_bytes_dn, dtSec),
		lan: calcRateMbps(prevNp.hw_bytes_lan, currNp.hw_bytes_lan, dtSec),
		total: calcRateMbps(prevNp.hw_bytes_total, currNp.hw_bytes_total, dtSec)
	};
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
		return { text: _('Unavailable'), cls: 'zx133-hw-badge-muted' };

	if (!optical.optical_signal)
		return { text: _('No optical signal'), cls: 'zx133-hw-badge-danger' };

	var stateName = optical.onu_state_name || '';

	if (!stateName && optical.onu_state) {
		var map = {
			1: 'O1',
			2: 'O2',
			3: 'O2-3',
			4: 'O4',
			5: 'O5',
			6: 'O6',
			7: 'O7'
		};
		stateName = map[optical.onu_state] || ('O' + optical.onu_state);
	}

	if (stateName === 'O5' || optical.service_ready)
		return { text: _('O5 Online'), cls: 'zx133-hw-badge-success' };

	if (stateName === 'O7')
		return { text: 'O7', cls: 'zx133-hw-badge-danger' };

	if (stateName)
		return { text: stateName, cls: 'zx133-hw-badge-warning' };

	return { text: _('Signal OK'), cls: 'zx133-hw-badge-primary' };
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
		return 'zx133-hw-fill-primary';
	if (rxDbm < -27 || rxDbm > -7)
		return 'zx133-hw-fill-danger';
	if (rxDbm < -24 || rxDbm > -9)
		return 'zx133-hw-fill-warning';

	return 'zx133-hw-fill-success';
}

function renderKpiSection(data, prev, dtSec) {
	var cpu = data.cpu || {};
	var cores = Array.isArray(cpu.cores) ? cpu.cores : [];
	var temps = Array.isArray(cpu.temps) ? cpu.temps : [];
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
		var barCls = idx % 2 === 0 ? 'zx133-hw-fill-primary' : 'zx133-hw-fill-success';

		if (barWidth >= 85)
			barCls = 'zx133-hw-fill-danger';
		else if (barWidth >= 65)
			barCls = 'zx133-hw-fill-warning';

		return E('div', { 'class': 'zx133-hw-core-row zx133-hw-mono' }, [
			E('span', { 'class': 'zx133-hw-core-label' }, 'CPU' + core.id),
			E('div', { 'class': 'zx133-hw-track' }, [
				E('div', { 'class': 'zx133-hw-fill ' + barCls, 'style': 'width:' + barWidth + '%' })
			]),
			E('span', { 'class': 'zx133-hw-core-pct' }, pct != null ? (pct + '%') : '--')
		]);
	});

	if (coreRows.length === 0) {
		coreRows.push(E('div', { 'class': 'zx133-hw-muted' }, _('No CPU core data')));
	}

	var cpuTempC = (cpu.temp_c != null) ? Number(cpu.temp_c) : null;

	if (cpuTempC == null) {
		for (var ti = 0; ti < temps.length; ti++) {
			var tItem = temps[ti];
			if (tItem && tItem.temp_c != null &&
			    (tItem.kind === 'cpu' || /^(cpu|soc|pvt)/i.test(tItem.label || ''))) {
				cpuTempC = Number(tItem.temp_c);
				break;
			}
		}
	}

	var cpuTempBadge = null;

	if (cpuTempC != null && !isNaN(cpuTempC)) {
		var cpuTempBadgeCls = cpuTempC >= 80 ? 'zx133-hw-badge-danger' :
			(cpuTempC >= 65 ? 'zx133-hw-badge-warning' : 'zx133-hw-badge-success');

		cpuTempBadge = E('span', { 'class': 'zx133-hw-badge zx133-hw-mono ' + cpuTempBadgeCls },
			cpuTempC.toFixed(1) + ' °C');
	}

	var loadArr = Array.isArray(cpu.load) ? cpu.load : [ 0, 0, 0 ];
	var loadStr = 'load: ' +
		Number(loadArr[0] || 0).toFixed(2) + ' ' +
		Number(loadArr[1] || 0).toFixed(2) + ' ' +
		Number(loadArr[2] || 0).toFixed(2);

	var extraTemps = temps.filter(function(t) {
		return t && t.temp_c != null &&
			t.kind !== 'cpu' && !/^(cpu|soc|pvt)/i.test(t.label || '');
	});

	if (extraTemps.length > 0) {
		var tempParts = extraTemps.map(function(t) {
			return t.label + ' ' + Number(t.temp_c || 0).toFixed(1) + '°C';
		});
		loadStr += ' · ' + tempParts.join(' · ');
	}

	var coreListCls = cores.length >= 4 ? 'zx133-hw-core-grid' : 'zx133-hw-core-list';
	var cpuTopRightChildren = [];

	if (cpuTempBadge)
		cpuTopRightChildren.push(cpuTempBadge);
	cpuTopRightChildren.push(E('span', { 'class': 'zx133-hw-mono' },
		totalCpuPct != null ? _('Total %d%%').format(totalCpuPct) : _('Sampling...')));

	var cpuTitleVal = (cpu.soc || 'ZX279133') + ' · ' + (cores.length || 2) +
		'× A53 @ ' + formatCpuFreq(cpu.cpu_mhz);

	if (cpuTempC != null && !isNaN(cpuTempC))
		cpuTitleVal += ' · ' + cpuTempC.toFixed(1) + ' °C';

	var cpuCard = E('div', { 'class': 'zx133-hw-card' }, [
		E('div', { 'class': 'zx133-hw-card-top' }, [
			E('span', {}, _('SoC / CPU Load & Temp')),
			E('div', { 'class': 'zx133-hw-card-top-right' }, cpuTopRightChildren)
		]),
		E('div', { 'class': 'zx133-hw-kpi-val' }, cpuTitleVal),
		E('div', { 'class': coreListCls }, coreRows),
		E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' }, loadStr)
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
	var optFooter = 'TX ' + txStr + ' · ' + voltStr;

	if (optical.bosa_vendor_pn)
		optFooter += ' · ' + optical.bosa_vendor_pn;

	var opticalCard = E('div', { 'class': 'zx133-hw-card' }, [
		E('div', { 'class': 'zx133-hw-card-top' }, [
			E('span', {}, _('RX Optical Power / Temp')),
			E('span', { 'class': 'zx133-hw-badge ' + optBadge.cls }, optBadge.text)
		]),
		E('div', { 'class': 'zx133-hw-kpi-val zx133-hw-mono' }, optMain),
		E('div', { 'class': 'zx133-hw-track' }, [
			E('div', {
				'class': 'zx133-hw-fill ' + rxBarColorClass(optM.rxDbm),
				'style': 'width:' + rxBarPercent(optM.rxDbm) + '%'
			})
		]),
		E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' }, optFooter)
	]);

	/* NP Hardware Offload & 8-Core NPU KPI card */
	var np = data.np || {};
	var prevNp = prev ? (prev.np || null) : null;
	var npRates = calcNpRates(prevNp, np, dtSec);
	var npCores = Array.isArray(np.cores) ? np.cores : [];
	var prevNpCoresMap = {};

	if (prevNp && Array.isArray(prevNp.cores)) {
		prevNp.cores.forEach(function(c) {
			prevNpCoresMap[c.id] = c;
		});
	}

	var npBadgeText = !np.available ? _('Unavailable') :
		(np.enabled && np.spa_active ? _('SPA Active') :
			(np.enabled && np.hw_ready ? _('PPU Ready') : _('Disabled')));
	var npBadgeCls = !np.available ? 'zx133-hw-badge-muted' :
		(np.enabled && np.spa_active ? 'zx133-hw-badge-primary' :
			(np.enabled && np.hw_ready ? 'zx133-hw-badge-success' : 'zx133-hw-badge-warning'));
	var npCap = np.flows_max || 2048;

	var npCorePctSum = 0;
	var npCorePctCnt = 0;
	var npCoreRows = npCores.map(function(core, idx) {
		var m = calcNpuCoreMetrics(prevNpCoresMap[core.id], core, dtSec, np.ppu_clk_mhz);
		var barWidth = m.pct != null ? m.pct : 0;

		if (m.pct != null) {
			npCorePctSum += m.pct;
			npCorePctCnt++;
		}

		return E('div', { 'class': 'zx133-hw-core-row zx133-hw-mono' }, [
			E('span', { 'class': 'zx133-hw-core-label' }, 'NPU' + core.id),
			E('div', { 'class': 'zx133-hw-track' }, [
				E('div', {
					'class': 'zx133-hw-fill ' + coreFillClass(barWidth, idx),
					'style': 'width:' + barWidth + '%'
				})
			]),
			E('span', { 'class': 'zx133-hw-core-pct' }, m.pct != null ? (m.pct + '%') : '--')
		]);
	});

	var totalNpuPct = npCorePctCnt > 0 ? Math.round(npCorePctSum / npCorePctCnt) : null;
	var npTopRightChildren = [
		E('span', { 'class': 'zx133-hw-badge ' + npBadgeCls }, npBadgeText),
		E('span', { 'class': 'zx133-hw-mono' },
			totalNpuPct != null ? _('Total %d%%').format(totalNpuPct) : _('Sampling...'))
	];

	var npTotalFooter = !np.available ?
		_('Requires debugfs zx279133-np') :
		_('Total ↓ %s · ↑ %s · LAN %s').format(
			formatBytes(np.hw_bytes_dn || 0),
			formatBytes(np.hw_bytes_up || 0),
			formatBytes(np.hw_bytes_lan || 0)
		);

	var npBodyNodes = [];

	if (npCoreRows.length > 0) {
		npBodyNodes.push(E('div', { 'class': 'zx133-hw-core-grid' }, npCoreRows));
	} else {
		npBodyNodes.push(E('div', { 'class': 'zx133-hw-muted' }, _('No NPU core data')));
	}

	if (np.available) {
		npBodyNodes.push(E('div', { 'class': 'zx133-hw-dir-row zx133-hw-mono' }, [
			E('span', { 'class': 'zx133-hw-dir-item' },
				_('%d / %d flows').format(np.flows_active || 0, npCap)),
			E('span', { 'class': 'zx133-hw-dir-item' }, [
				E('span', { 'class': 'zx133-hw-rx-label' }, '↓'),
				E('strong', {}, formatMbps(npRates.dn)),
				E('span', {}, '·'),
				E('span', { 'class': 'zx133-hw-tx-label' }, '↑'),
				E('strong', {}, formatMbps(npRates.up)),
				E('span', {}, '·'),
				E('span', { 'class': 'zx133-hw-lan-label' }, '⇄'),
				E('strong', {}, formatMbps(npRates.lan))
			])
		]));
	} else {
		npBodyNodes.push(E('div', { 'class': 'zx133-hw-muted' }, '--'));
	}

	var useIdmWifiKpi = !(data.woe && data.woe.available) && np.idm_wifi && np.idm_wifi.available;

	var npCard = E('div', { 'class': 'zx133-hw-card' }, [
		E('div', { 'class': 'zx133-hw-card-top' }, [
			E('span', {}, _('NPU Cores & Flow Offload')),
			E('div', { 'class': 'zx133-hw-card-top-right' }, npTopRightChildren)
		]),
		E('div', { 'class': 'zx133-hw-kpi-val zx133-hw-mono' },
			np.available ?
				(useIdmWifiKpi ?
					_('8× PPU @ %dMHz + IDM Zero-Copy Wi-Fi').format(np.ppu_clk_mhz || 1000) :
					_('8× PPU @ %dMHz + 2× WOE v2').format(np.ppu_clk_mhz || 1000)) :
				_('Not detected'))
	].concat(npBodyNodes).concat([
		E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' }, npTotalFooter)
	]));

	/* Memory KPI card */
	var mem = data.memory || {};
	var totalKb = mem.total_kb || 0;
	var availKb = mem.available_kb || 0;
	var usedKb = totalKb > availKb ? (totalKb - availKb) : 0;
	var memPct = totalKb > 0 ? Math.round((usedKb / totalKb) * 100) : 0;
	var memBarCls = memPct >= 85 ? 'zx133-hw-fill-danger' :
		(memPct >= 70 ? 'zx133-hw-fill-warning' : 'zx133-hw-fill-primary');
	var ddrLabel = mem.ddr_mb ? (_('Physical Memory (%d MB)').format(mem.ddr_mb)) : _('Physical Memory');

	var memCard = E('div', { 'class': 'zx133-hw-card' }, [
		E('div', { 'class': 'zx133-hw-card-top' }, [
			E('span', {}, ddrLabel),
			E('span', { 'class': 'zx133-hw-mono' }, memPct + '%')
		]),
		E('div', { 'class': 'zx133-hw-kpi-val zx133-hw-mono' },
			Math.round(usedKb / 1024) + ' / ' + Math.round(totalKb / 1024) + ' MiB'),
		E('div', { 'class': 'zx133-hw-track' }, [
			E('div', {
				'class': 'zx133-hw-fill ' + memBarCls,
				'style': 'width:' + memPct + '%'
			})
		]),
		E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' },
			_('Reserved %d MiB · Free %d MiB').format(
				mem.reserved_mb || 0,
				Math.round(availKb / 1024)
			))
	]);

	var sideStack = E('div', { 'class': 'zx133-hw-kpi-stack' }, [
		opticalCard,
		memCard
	]);

	return E('section', { 'class': 'zx133-hw-kpi-grid' }, [
		cpuCard, npCard, sideStack
	]);
}

function renderPortsAndNpSection(data, prev, dtSec) {
	var ports = Array.isArray(data.ports) ? data.ports : [];
	var optical = data.optical || {};
	var np = data.np || {};
	var prevNp = prev ? (prev.np || null) : null;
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

		var cardCls = 'zx133-hw-port';
		var badgeText = _('Disconnected');
		var badgeCls = 'zx133-hw-badge-muted';
		var dotCls = 'zx133-hw-dot-muted';
		var linkText = port.via_chip201 ? _('Chip_201 ready (2.5G)') : _('No carrier');
		var portTitle = port.name.toUpperCase() + (port.via_chip201 ? ' (2.5G)' : '');

		if (isPon) {
			cardCls += isUp ? ' zx133-hw-port-pon' : ' zx133-hw-port-down';
			badgeText = _('Optical');
			badgeCls = isUp ? 'zx133-hw-badge-primary' : 'zx133-hw-badge-muted';
			dotCls = isUp ? 'zx133-hw-dot-primary' : 'zx133-hw-dot-muted';
			linkText = formatPonMode(optical.active_mode || optical.configured_mode);
		} else if (isUp) {
			var spd = port.speed > 0 ? port.speed : 0;
			var duplexLabel = port.duplex === 'half' ? _('Half') : _('Full');

			if (spd >= 2500) {
				cardCls += ' zx133-hw-port-fast';
				badgeText = spd === 2500 ? '2.5G' : (spd + 'M');
				badgeCls = 'zx133-hw-badge-primary';
				dotCls = 'zx133-hw-dot-primary';
			} else if (spd >= 1000) {
				cardCls += ' zx133-hw-port-up';
				badgeText = spd + 'M';
				badgeCls = 'zx133-hw-badge-success';
				dotCls = 'zx133-hw-dot-success';
			} else if (spd > 0) {
				cardCls += ' zx133-hw-port-up';
				badgeText = spd + 'M';
				badgeCls = 'zx133-hw-badge-warning';
				dotCls = 'zx133-hw-dot-warning';
			} else {
				cardCls += ' zx133-hw-port-up';
				badgeText = _('Up');
				badgeCls = 'zx133-hw-badge-success';
				dotCls = 'zx133-hw-dot-success';
			}

			linkText = spd > 0 ? (spd + 'M ' + duplexLabel) : _('Link Up');
			if (port.via_chip201)
				linkText += ' · Chip_201';
		} else {
			cardCls += ' zx133-hw-port-down';
		}

		return E('div', { 'class': cardCls }, [
			E('div', { 'class': 'zx133-hw-port-head' }, [
				E('span', { 'class': 'zx133-hw-port-name zx133-hw-mono' }, portTitle),
				E('span', { 'class': 'zx133-hw-badge ' + badgeCls }, badgeText)
			]),
			E('div', { 'class': 'zx133-hw-port-link' }, [
				E('span', { 'class': 'zx133-hw-dot ' + dotCls }),
				E('span', {}, linkText)
			]),
			E('div', { 'class': 'zx133-hw-rate-box zx133-hw-mono' }, [
				E('div', { 'class': 'zx133-hw-rate-row' }, [
					E('span', { 'class': isUp ? 'zx133-hw-rx-label' : 'zx133-hw-muted' }, '↓ ' + _('RX')),
					E('strong', {}, formatMbps(isUp ? rxMbps : 0))
				]),
				E('div', { 'class': 'zx133-hw-rate-row' }, [
					E('span', { 'class': isUp ? 'zx133-hw-tx-label' : 'zx133-hw-muted' }, '↑ ' + _('TX')),
					E('strong', {}, formatMbps(isUp ? txMbps : 0))
				])
			]),
			E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' }, [
				E('div', {}, _('Total RX') + ': ' + formatBytes(port.rx_bytes)),
				E('div', {}, _('Total TX') + ': ' + formatBytes(port.tx_bytes))
			])
		]);
	});

	if (portCards.length === 0) {
		portCards.push(E('div', { 'class': 'zx133-hw-muted' }, _('No physical Ethernet/PON interfaces found.')));
	}

	/* NP Hardware Offload Details */
	var npRates = calcNpRates(prevNp, np, dtSec);
	var npBox;

	if (!np.available) {
		npBox = E('div', { 'class': 'zx133-hw-pp-box' }, [
			E('div', { 'class': 'zx133-hw-pp-head' }, [
				E('span', { 'class': 'zx133-hw-pp-title' },
					_('NP Hardware Flow Offload (PPU Fast-L3 + SE_SMMU0 ERAM + SE_STAT + SPA)')),
				E('span', { 'class': 'zx133-hw-badge zx133-hw-badge-muted' }, _('Unavailable'))
			]),
			E('div', { 'class': 'zx133-hw-muted' },
				_('Cannot read /sys/kernel/debug/zx279133-np/offload. Make sure debugfs is mounted and zx279132_eth is loaded.'))
		]);
	} else {
		var npCap = np.flows_max || 2048;
		var spaStatusText = !np.enabled ? _('Off') :
			(np.spa_active ? _('Accelerating') : _('Standby'));
		var spaBadgeCls = !np.enabled ? 'zx133-hw-badge-muted' :
			(np.spa_active ? 'zx133-hw-badge-success' : 'zx133-hw-badge-warning');

		var totalFooterStr = _('Total offloaded: %s').format(formatBytes(np.hw_bytes_total || 0));

		var npCores = Array.isArray(np.cores) ? np.cores : [];
		var prevNpCoresMap = {};

		if (prevNp && Array.isArray(prevNp.cores)) {
			prevNp.cores.forEach(function(c) {
				prevNpCoresMap[c.id] = c;
			});
		}

		var woeData = data.woe || {};
		var prevWoeData = prev ? (prev.woe || {}) : {};
		var woeEngs = Array.isArray(woeData.engines) ? woeData.engines : [];
		var prevWoeEngs = Array.isArray(prevWoeData.engines) ? prevWoeData.engines : [];
		var woeEngMap = {};
		var prevWoeEngMap = {};

		woeEngs.forEach(function(eng) {
			if (eng)
				woeEngMap[eng.id] = eng;
		});
		prevWoeEngs.forEach(function(eng) {
			if (eng)
				prevWoeEngMap[eng.id] = eng;
		});

		var totalNpuPps = 0;
		var totalHitPps = 0;
		var npuDetailCards = npCores.map(function(core, idx) {
			var m = calcNpuCoreMetrics(prevNpCoresMap[core.id], core, dtSec, np.ppu_clk_mhz);
			var barWidth = m.pct != null ? m.pct : 0;

			totalNpuPps += m.pps;
			totalHitPps += m.hitPps;

			return E('div', { 'class': 'zx133-hw-npu-core' }, [
				E('div', { 'class': 'zx133-hw-npu-core-top zx133-hw-mono' }, [
					E('span', {}, 'NPU' + core.id + ' (ME' + core.id + ')'),
					E('strong', {}, m.pct != null ? (m.pct + '%') : '--')
				]),
				E('div', { 'class': 'zx133-hw-track' }, [
					E('div', {
						'class': 'zx133-hw-fill ' + coreFillClass(barWidth, idx),
						'style': 'width:' + barWidth + '%'
					})
				]),
				E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' },
					_('%s · Hit %s').format(formatPps(m.pps), formatCount(core.hit_pkts || 0)))
			]);
		});

		var idmWifi = np.idm_wifi || {};
		var prevIdmWifi = prevNp ? (prevNp.idm_wifi || {}) : {};
		var useIdmWifi = !woeData.available && idmWifi.available;

		if (useIdmWifi) {
			[ { band: 0, label: 'IDM0 (2.4G)', pktsKey: 'band0_pkts', bytesKey: 'band0_bytes' },
			  { band: 1, label: 'IDM1 (5G)', pktsKey: 'band1_pkts', bytesKey: 'band1_bytes' } ].forEach(function(item, wIdx) {
				var curPkts = idmWifi[item.pktsKey] || 0;
				var prevPkts = prevIdmWifi[item.pktsKey] != null ? prevIdmWifi[item.pktsKey] : null;
				var pps = (dtSec > 0 && prevPkts != null && curPkts >= prevPkts) ?
					((curPkts - prevPkts) / dtSec) : 0;
				var pct = Math.min(100, Math.round((pps / 150000) * 100));
				var barWidth = idmWifi.enabled ? pct : 0;
				var statusStr = !idmWifi.enabled ? _('Standby') :
					(prevPkts != null ? (pct + '%') : '--');

				npuDetailCards.push(E('div', { 'class': 'zx133-hw-npu-core' }, [
					E('div', { 'class': 'zx133-hw-npu-core-top zx133-hw-mono' }, [
						E('span', {}, item.label),
						E('strong', {}, statusStr)
					]),
					E('div', { 'class': 'zx133-hw-track' }, [
						E('div', {
							'class': 'zx133-hw-fill ' + coreFillClass(barWidth, npCores.length + wIdx),
							'style': 'width:' + barWidth + '%'
						})
					]),
					E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' },
						_('%s · HW TX %s').format(
							formatPps(pps),
							formatCount(curPkts)
						))
				]));
			});
		} else {
			[ { id: 0, label: 'WOE0 (2.4G)' }, { id: 1, label: 'WOE1 (5G)' } ].forEach(function(item, wIdx) {
				var eng = woeEngMap[item.id] || null;
				var prevEng = prevWoeEngMap[item.id] || null;
				var wm = calcWoeCoreMetrics(prevEng, eng, dtSec);
				var barWidth = (eng && eng.started && wm.pct != null) ? wm.pct : 0;
				var statusStr = (!eng || !eng.started) ? _('Standby') :
					(wm.pct != null ? (wm.pct + '%') : '--');

				npuDetailCards.push(E('div', { 'class': 'zx133-hw-npu-core' }, [
					E('div', { 'class': 'zx133-hw-npu-core-top zx133-hw-mono' }, [
						E('span', {}, item.label),
						E('strong', {}, statusStr)
					]),
					E('div', { 'class': 'zx133-hw-track' }, [
						E('div', {
							'class': 'zx133-hw-fill ' + coreFillClass(barWidth, npCores.length + wIdx),
							'style': 'width:' + barWidth + '%'
						})
					]),
					E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' },
						_('%s · HW TX %s').format(
							formatPps(wm.pps),
							formatCount(eng ? (eng.hw_tx_done || 0) : 0)
						))
				]));
			});
		}

		var npuCoresBox = E('div', { 'class': 'zx133-hw-npu-box' }, [
			E('div', { 'class': 'zx133-hw-npu-head' }, [
				E('span', { 'class': 'zx133-hw-pp-title' },
					useIdmWifi ?
						_('NPU Micro-Engine Cores (8× PPU @ %dMHz + IDM Zero-Copy Wi-Fi)').format(np.ppu_clk_mhz || 1000) :
						_('NPU Micro-Engine Cores (8× PPU @ %dMHz + 2× WOE v2)').format(np.ppu_clk_mhz || 1000)),
				E('span', { 'class': 'zx133-hw-muted zx133-hw-mono' },
					_('Dispatch %s · Offload hit %s').format(
						formatPps(totalNpuPps),
						formatPps(totalHitPps)
					))
			]),
			E('div', { 'class': 'zx133-hw-npu-grid' }, npuDetailCards)
		]);

		var hasChip201Port = ports.some(function(p) { return p && p.via_chip201; });
		var chip201Line = !np.chip201_present ?
			_('Chip_201: Not detected') :
			((hasChip201Port || np.chip201_trunk_10g) ?
				_('Chip_201 10G Trunk: %s').format(np.chip201_trunk_10g ? _('Online') : _('Down')) :
				_('Chip_201 GPIO Expander: %s').format(_('Online')));

		npBox = E('div', { 'class': 'zx133-hw-pp-box' }, [
			E('div', { 'class': 'zx133-hw-pp-head' }, [
				E('span', { 'class': 'zx133-hw-pp-title' },
					_('NP Hardware Flow Offload (PPU Fast-L3 + SE_SMMU0 ERAM + SE_STAT + SPA)')),
				E('div', { 'class': 'zx133-hw-pp-badges' }, [
					E('span', { 'class': 'zx133-hw-badge ' + spaBadgeCls },
						_('SPA Engine') + ': ' + spaStatusText),
					E('span', {
						'class': 'zx133-hw-badge ' + (np.hw_ready ?
							'zx133-hw-badge-primary' : 'zx133-hw-badge-muted')
					}, _('PPU Microcode') + ': ' + _('%d insns').format(np.ppu_prog_len || 0)),
					E('span', { 'class': 'zx133-hw-badge zx133-hw-badge-muted' },
						_('ERAM Capacity') + ': ' + _('%d flows (256×8)').format(npCap))
				])
			]),
			npuCoresBox,
			E('div', { 'class': 'zx133-hw-pp-grid' }, [
				E('div', { 'class': 'zx133-hw-pp-card' }, [
					E('div', { 'class': 'zx133-hw-muted' }, _('ERAM Hash Table (256 buckets × 8 ways)')),
					E('div', { 'class': 'zx133-hw-pp-val zx133-hw-mono' },
						_('%d / %d active').format(np.flows_active || 0, npCap)),
					E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' },
						_('Added %s · Deleted %s · Hash full %s').format(
							formatCount(np.flows_added),
							formatCount(np.flows_deleted),
							formatCount(np.hash_full)
						))
				]),
				E('div', { 'class': 'zx133-hw-pp-card' }, [
					E('div', { 'class': 'zx133-hw-muted' }, _('NP Hardware Forwarding (WAN & LAN/Wi-Fi)')),
					E('div', { 'class': 'zx133-hw-dir-row zx133-hw-mono' }, [
						E('span', { 'class': 'zx133-hw-dir-item' }, [
							E('span', { 'class': 'zx133-hw-rx-label' }, '↓ ' + _('WAN DN')),
							E('strong', {}, formatMbps(npRates.dn))
						]),
						E('span', { 'class': 'zx133-hw-muted' },
							formatCount(np.hw_pkts_dn) + ' ' + _('pkts'))
					]),
					E('div', { 'class': 'zx133-hw-dir-row zx133-hw-mono' }, [
						E('span', { 'class': 'zx133-hw-dir-item' }, [
							E('span', { 'class': 'zx133-hw-tx-label' }, '↑ ' + _('WAN UP')),
							E('strong', {}, formatMbps(npRates.up))
						]),
						E('span', { 'class': 'zx133-hw-muted' },
							formatCount(np.hw_pkts_up) + ' ' + _('pkts'))
					]),
					E('div', { 'class': 'zx133-hw-dir-row zx133-hw-mono' }, [
						E('span', { 'class': 'zx133-hw-dir-item' }, [
							E('span', { 'class': 'zx133-hw-lan-label' }, '⇄ ' + _('LAN/Wi-Fi')),
							E('strong', {}, formatMbps(npRates.lan))
						]),
						E('span', { 'class': 'zx133-hw-muted' },
							formatCount(np.hw_pkts_lan) + ' ' + _('pkts'))
					]),
					E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' }, totalFooterStr)
				]),
				E('div', { 'class': 'zx133-hw-pp-card' }, [
					E('div', { 'class': 'zx133-hw-muted' }, _('PPU / SE_SMMU0 / Chip_201 Status')),
					E('div', { 'class': 'zx133-hw-pp-val zx133-hw-mono' },
						_('Lookup: %s · Stat valid: %d').format(
							formatCount(np.smmu0_ikey),
							np.se_stat_vld || 0
						)),
					E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' },
						_('PPU cnt %s · Drop %s · UOPC data %s').format(
							formatCount(np.ppu_cnt0),
							formatCount(np.ppu_drop),
							formatCount(np.uopc_nomci)
						)),
					E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' }, chip201Line)
				])
			])
		]);
	}

	var woe = data.woe || {};
	var woeEngines = Array.isArray(woe.engines) ? woe.engines : [];
	var woe0 = null;
	var woe1 = null;

	woeEngines.forEach(function(e) {
		if (e && e.id === 0)
			woe0 = e;
		else if (e && e.id === 1)
			woe1 = e;
	});

	function woeBadge(eng, label) {
		if (!eng || !woe.available)
			return E('span', { 'class': 'zx133-hw-badge zx133-hw-badge-muted' }, label + ': ' + _('Unavailable'));
		if (eng.started)
			return E('span', { 'class': 'zx133-hw-badge zx133-hw-badge-success' }, label + ': ' + _('Active'));
		if (eng.attached)
			return E('span', { 'class': 'zx133-hw-badge zx133-hw-badge-warning' }, label + ': ' + _('Attached'));
		return E('span', { 'class': 'zx133-hw-badge zx133-hw-badge-muted' }, label + ': ' + _('Offline'));
	}

	function renderWoeCard(title, eng) {
		if (!eng) {
			return E('div', { 'class': 'zx133-hw-pp-card' }, [
				E('div', { 'class': 'zx133-hw-muted' }, title),
				E('div', { 'class': 'zx133-hw-pp-val zx133-hw-mono' }, _('Not attached')),
				E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' }, '--')
			]);
		}

		var ringMeta = [];

		if (eng.hw_ring != null)
			ringMeta.push('ring ' + eng.hw_ring);
		if (eng.red_qid)
			ringMeta.push('qid ' + eng.red_qid);
		if (eng.trigger_pa)
			ringMeta.push('trigger ' + eng.trigger_pa);
		ringMeta.push('wifi ' + eng.wifi_rd + '/' + eng.wifi_wr);
		ringMeta.push('cpu ' + eng.cpu_rd + '/' + eng.cpu_wr);

		return E('div', { 'class': 'zx133-hw-pp-card' }, [
			E('div', { 'class': 'zx133-hw-muted' }, title),
			E('div', { 'class': 'zx133-hw-pp-val zx133-hw-mono' },
				_('HW TX %s · CPU %s').format(
					formatCount(eng.hw_tx_done),
					formatCount(eng.cpu_tx_done)
				)),
			E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' },
				_('Tokens freed %s · Kicks %s').format(
					formatCount(eng.tokens_freed),
					formatCount(eng.cpu_kicks)
				)),
			E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' }, ringMeta.join(' · '))
		]);
	}

	var idmWifiInfo = np.idm_wifi || {};
	var useIdmWifiBox = !woe.available && idmWifiInfo.available;
	var woeBox;

	if (useIdmWifiBox) {
		var idmBadgeCls = idmWifiInfo.enabled ? 'zx133-hw-badge-success' : 'zx133-hw-badge-warning';
		var idmBadgeState = idmWifiInfo.enabled ? _('Active') : _('Standby');

		woeBox = E('div', { 'class': 'zx133-hw-pp-box' }, [
			E('div', { 'class': 'zx133-hw-pp-head' }, [
				E('span', { 'class': 'zx133-hw-pp-title' },
					_('IDM Zero-Copy Wi-Fi Hardware Offload (NP PPU → IDM PagePool → mac80211 AQL → MT7916)')),
				E('div', { 'class': 'zx133-hw-pp-badges' }, [
					E('span', { 'class': 'zx133-hw-badge ' + idmBadgeCls }, 'IDM0 2.4G: ' + idmBadgeState),
					E('span', { 'class': 'zx133-hw-badge ' + idmBadgeCls }, 'IDM1 5G: ' + idmBadgeState)
				])
			]),
			E('div', { 'class': 'zx133-hw-pp-grid' }, [
				E('div', { 'class': 'zx133-hw-pp-card' }, [
					E('div', { 'class': 'zx133-hw-muted' }, _('IDM0 (2.4 GHz · Zero-Copy PagePool)')),
					E('div', { 'class': 'zx133-hw-pp-val zx133-hw-mono' },
						_('TX %s · %s').format(
							formatCount(idmWifiInfo.band0_pkts || 0),
							formatBytes(idmWifiInfo.band0_bytes || 0)
						)),
					E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' },
						'NP PPU -> IDM QID 0x193 -> mac80211 fq_codel + AQL')
				]),
				E('div', { 'class': 'zx133-hw-pp-card' }, [
					E('div', { 'class': 'zx133-hw-muted' }, _('IDM1 (5 GHz · Zero-Copy PagePool)')),
					E('div', { 'class': 'zx133-hw-pp-val zx133-hw-mono' },
						_('TX %s · %s').format(
							formatCount(idmWifiInfo.band1_pkts || 0),
							formatBytes(idmWifiInfo.band1_bytes || 0)
						)),
					E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' },
						'NP PPU -> IDM QID 0x193 -> mac80211 fq_codel + AQL')
				]),
				E('div', { 'class': 'zx133-hw-pp-card' }, [
					E('div', { 'class': 'zx133-hw-muted' }, _('IDM PagePool & Direct Fastpath')),
					E('div', { 'class': 'zx133-hw-pp-val zx133-hw-mono' },
						_('%d pages · %s').format(
							idmWifiInfo.pool_pages || 2048,
							formatBytes(idmWifiInfo.bytes || 0)
						)),
					E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' },
						_('Total %s pkts · Drops %s').format(
							formatCount(idmWifiInfo.pkts || 0),
							formatCount(idmWifiInfo.drops || 0)
						)),
					E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' },
						'Ports 32..47 -> napi_build_skb() -> dev_queue_xmit()')
				])
			])
		]);
	} else if (!woe.available) {
		woeBox = E('div', { 'class': 'zx133-hw-pp-box' }, [
			E('div', { 'class': 'zx133-hw-pp-head' }, [
				E('span', { 'class': 'zx133-hw-pp-title' },
					_('WOE v2 Wi-Fi Hardware Offload (WOE0 2.4G + WOE1 5G + MT7916 WFDMA)')),
				E('span', { 'class': 'zx133-hw-badge zx133-hw-badge-muted' }, _('Unavailable'))
			]),
			E('div', { 'class': 'zx133-hw-muted' },
				_('Cannot read /sys/kernel/debug/zx279133-np/woe.'))
		]);
	} else {
		var ddrMib = woe.ddr_size ? Math.round(woe.ddr_size / (1024 * 1024)) : 0;
		var tok0Range = woe0 ? (woe0.token_start + '..' + woe0.token_end) : '1024..3071';
		var tok1Range = woe1 ? (woe1.token_start + '..' + woe1.token_end) : '3072..7167';
		var sharedIrq = (woe0 ? (woe0.irq || 0) : 0) + (woe1 ? (woe1.irq || 0) : 0);
		var tkplaMiss = (woe0 ? (woe0.tkpla_miss || 0) : 0) + (woe1 ? (woe1.tkpla_miss || 0) : 0);
		var ddrVal = (woe.ddr_pa || '0x9a000000') + ' (' + ddrMib + ' MiB)' +
			(woe.pcie_bar0 ? (' · BAR0 ' + woe.pcie_bar0) : '');

		woeBox = E('div', { 'class': 'zx133-hw-pp-box' }, [
			E('div', { 'class': 'zx133-hw-pp-head' }, [
				E('span', { 'class': 'zx133-hw-pp-title' },
					_('WOE v2 Wi-Fi Hardware Offload (WOE0 2.4G + WOE1 5G + MT7916 WFDMA)')),
				E('div', { 'class': 'zx133-hw-pp-badges' }, [
					woeBadge(woe0, 'WOE0 2.4G'),
					woeBadge(woe1, 'WOE1 5G')
				])
			]),
			E('div', { 'class': 'zx133-hw-pp-grid' }, [
				renderWoeCard(_('WOE0 (2.4 GHz · Port 49 · QID 0x187)'), woe0),
				renderWoeCard(_('WOE1 (5 GHz · Port 50 · QID 0x189)'), woe1),
				E('div', { 'class': 'zx133-hw-pp-card' }, [
					E('div', { 'class': 'zx133-hw-muted' }, _('WOE v2 DDR & TKPLA Token Pool')),
					E('div', { 'class': 'zx133-hw-pp-val zx133-hw-mono' }, ddrVal),
					E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' },
						_('Tokens: WOE0 %s · WOE1 %s').format(tok0Range, tok1Range)),
					E('div', { 'class': 'zx133-hw-muted zx133-hw-mono' },
						_('TKPLA paired %s · Shared IRQ %s · Miss %s').format(
							formatCount(woe.tkpla_paired || 0),
							formatCount(sharedIrq),
							formatCount(tkplaMiss)
						))
				])
			])
		]);
	}

	return E('section', { 'class': 'zx133-hw-panel' }, [
		E('div', { 'class': 'zx133-hw-panel-head' }, [
			E('h3', {}, _('Physical Network Interfaces & NP Hardware Acceleration')),
			E('span', { 'class': 'zx133-hw-muted zx133-hw-mono' },
				hasChip201Port ?
					(useIdmWifiBox ?
						'ZX279133 NP (8× PPU + Chip_201 10GBASE-R→2.5G + 3× GEPHY + IDM Wi-Fi)' :
						'ZX279133 NP (8× PPU + Chip_201 10GBASE-R→2.5G + 3× GEPHY + WOE v2)') :
					(useIdmWifiBox ?
						'ZX279133 NP (8× PPU + 4× GEPHY + Chip_201 + IDM Wi-Fi)' :
						'ZX279133 NP (8× PPU + 4× GEPHY + Chip_201 + WOE v2)'))
		]),
		E('div', { 'class': 'zx133-hw-panel-body' }, [
			E('div', { 'class': 'zx133-hw-ports-grid' }, portCards),
			npBox,
			woeBox
		])
	]);
}

return view.extend({
	load: function() {
		return callHwStatus();
	},

	render: function(initialData) {
		var self = this;

		if (!document.getElementById('zx133-hw-css')) {
			var cssHref = L.resource('view/zx279133-hw/status.css');
			var link = document.createElement('link');
			link.id = 'zx133-hw-css';
			link.rel = 'stylesheet';
			link.href = cssHref + (cssHref.indexOf('?') >= 0 ? '&' : '?') + 'v=1';
			document.head.appendChild(link);
		}

		this.prevData = null;
		this.currData = initialData || {};
		this.polling = true;

		var contentBox = E('div', { 'id': 'zx133-hw-content' });
		var pollDot = E('span', { 'class': 'zx133-hw-dot zx133-hw-dot-success' });
		var pollLabel = E('span', {}, _('Auto refresh: On (3s)'));

		var updateView = function(nextData) {
			var prev = self.currData;
			var dtSec = 0;

			if (prev && prev.uptime != null && nextData && nextData.uptime != null)
				dtSec = nextData.uptime - prev.uptime;

			self.prevData = prev;
			self.currData = nextData || {};

			dom.content(contentBox, [
				renderKpiSection(self.currData, self.prevData, dtSec),
				renderPortsAndNpSection(self.currData, self.prevData, dtSec)
			]);
		};

		var doRefresh = function() {
			return callHwStatus().then(function(nextData) {
				updateView(nextData);
			});
		};

		var pollBtn = E('button', {
			'type': 'button',
			'class': 'zx133-hw-btn',
			'click': function() {
				self.polling = !self.polling;
				pollDot.className = 'zx133-hw-dot ' +
					(self.polling ? 'zx133-hw-dot-success' : 'zx133-hw-dot-muted');
				dom.content(pollLabel, self.polling ?
					_('Auto refresh: On (3s)') : _('Auto refresh: Paused'));
			}
		}, [ pollDot, pollLabel ]);

		var refreshBtn = E('button', {
			'type': 'button',
			'class': 'zx133-hw-btn zx133-hw-btn-primary',
			'click': function() {
				doRefresh();
			}
		}, _('Refresh now'));

		var boardModel = (this.currData.cpu && this.currData.cpu.model) ?
			this.currData.cpu.model : 'ZTE ZXHN G7615AV5';

		dom.content(contentBox, [
			renderKpiSection(this.currData, null, 0),
			renderPortsAndNpSection(this.currData, null, 0)
		]);

		window.setTimeout(function() {
			if (self.polling)
				doRefresh();
		}, 900);

		poll.add(function() {
			if (!self.polling)
				return Promise.resolve();
			return doRefresh();
		}, 3);

		return E('div', { 'class': 'zx133-hw-root' }, [
			E('div', { 'class': 'zx133-hw-header' }, [
				E('div', { 'class': 'zx133-hw-title-wrap' }, [
					E('div', { 'class': 'zx133-hw-logo' }, 'ZX'),
					E('div', {}, [
						E('h2', {}, _('ZX279133 Hardware Status')),
						E('div', { 'class': 'zx133-hw-subtitle' }, boardModel)
					])
				]),
				E('div', { 'class': 'zx133-hw-controls' }, [ pollBtn, refreshBtn ])
			]),
			contentBox
		]);
	},

	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
