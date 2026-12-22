#!/usr/bin/env ucode
// SPDX-License-Identifier: Apache-2.0

'use strict';

import { access, lsdir, popen, readfile } from 'fs';

function read_text(path) {
	let data = readfile(path);

	if (data == null)
		return null;

	return trim(join('', split(data, '\x00')));
}

function read_num(path) {
	let text = read_text(path);

	if (text == null || text == '')
		return null;

	let m = match(text, /^-?\d+$/);

	if (!m)
		return null;

	return +text;
}

function read_first_text(paths) {
	for (let p in paths) {
		let text = readfile(p);

		if (text != null && text != '')
			return text;
	}

	return null;
}

function read_clk_mhz(paths, fallback_mhz) {
	for (let p in paths) {
		let hz = read_num(p);

		if (hz != null && hz > 0)
			return int(hz / 1000000 + 0.5);
	}

	return fallback_mhz;
}

function normalize_hex_addr(addr) {
	if (!addr)
		return '';

	let m = match(addr, /^0x0+([0-9a-fA-F]+)$/);

	return m ? ('0x' + lc(m[1])) : addr;
}

function read_uptime() {
	let text = read_text('/proc/uptime');

	if (!text)
		return null;

	let parts = split(text, /\s+/);

	return length(parts) > 0 ? +parts[0] : null;
}

function read_temps() {
	let temps = [];
	let thermal_entries = lsdir('/sys/class/thermal') || [];

	sort(thermal_entries);

	for (let entry in thermal_entries) {
		if (!match(entry, /^thermal_zone\d+$/))
			continue;

		let base = '/sys/class/thermal/' + entry;
		let raw = read_num(base + '/temp');

		if (raw == null || raw <= -273000)
			continue;

		let ztype = read_text(base + '/type') || entry;
		let is_cpu = match(ztype, /^(cpu|soc|pvt)/i) != null;

		push(temps, {
			label: is_cpu ? 'CPU' : ztype,
			temp_c: raw / 1000.0,
			kind: is_cpu ? 'cpu' : 'thermal'
		});
	}

	let ieee_entries = lsdir('/sys/class/ieee80211') || [];

	sort(ieee_entries);

	for (let phy in ieee_entries) {
		if (!match(phy, /^phy\d+$/))
			continue;

		let dirs = [
			'/sys/class/ieee80211/' + phy,
			'/sys/class/ieee80211/' + phy + '/hwmon',
			'/sys/class/ieee80211/' + phy + '/device/hwmon'
		];

		for (let hroot in dirs) {
			if (!access(hroot, 'r'))
				continue;

			let hmons = lsdir(hroot) || [];
			let found = false;

			sort(hmons);

			for (let hm in hmons) {
				if (!match(hm, /^hwmon\d+$/))
					continue;

				let raw = read_num(hroot + '/' + hm + '/temp1_input');

				if (raw == null || raw <= -273000)
					continue;

				push(temps, {
					label: 'Wi-Fi ' + phy,
					temp_c: raw / 1000.0,
					kind: 'wifi'
				});
				found = true;
				break;
			}

			if (found)
				break;
		}
	}

	return temps;
}

function read_cpu() {
	let model = read_text('/proc/device-tree/model') || 'ZTE ZXHN G7615AV5';
	let compat = read_text('/proc/device-tree/compatible') || '';
	let soc = 'ZX279133';

	if (index(compat, 'zx279133') >= 0)
		soc = 'ZX279133';
	else if (index(compat, 'zx279132') >= 0)
		soc = 'ZX279132';
	else if (index(compat, 'zx279131') >= 0)
		soc = 'ZX279131';

	let cpu_mhz = read_clk_mhz([
		'/sys/kernel/debug/clk/a53_mclk/clk_rate',
		'/sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq'
	], 1100);
	let load = [ 0, 0, 0 ];
	let load_text = read_text('/proc/loadavg');

	if (load_text) {
		let lp = split(load_text, /\s+/);

		if (length(lp) >= 3)
			load = [ +lp[0], +lp[1], +lp[2] ];
	}

	let total = null;
	let cores = [];
	let stat_text = readfile('/proc/stat');

	if (stat_text) {
		for (let line in split(stat_text, '\n')) {
			let m = match(line, /^(cpu(\d*))\s+(.+)$/);

			if (!m)
				continue;

			let cols = split(trim(m[3]), /\s+/);

			if (length(cols) < 4)
				continue;

			let user = +cols[0];
			let nice = +cols[1];
			let sys = +cols[2];
			let idle = +cols[3];
			let iowait = length(cols) > 4 ? +cols[4] : 0;
			let irq = length(cols) > 5 ? +cols[5] : 0;
			let softirq = length(cols) > 6 ? +cols[6] : 0;
			let steal = length(cols) > 7 ? +cols[7] : 0;
			let all = user + nice + sys + idle + iowait + irq + softirq + steal;
			let idle_all = idle + iowait;

			if (m[2] == '') {
				total = { total: all, idle: idle_all };
			} else {
				push(cores, {
					id: +m[2],
					total: all,
					idle: idle_all
				});
			}
		}
	}

	let temps = read_temps();
	let cpu_temp_c = null;

	for (let t in temps) {
		if (t.kind == 'cpu' && t.temp_c != null) {
			cpu_temp_c = t.temp_c;
			break;
		}
	}

	return {
		model: model,
		soc: soc,
		cpu_mhz: cpu_mhz,
		load: load,
		total: total,
		cores: cores,
		temp_c: cpu_temp_c,
		temps: temps
	};
}

function read_memory() {
	let mem_text = readfile('/proc/meminfo');
	let info = {
		total_kb: 0,
		available_kb: 0,
		free_kb: 0,
		buffers_kb: 0,
		cached_kb: 0,
		ddr_mb: 0,
		reserved_mb: 0
	};

	if (!mem_text)
		return info;

	for (let line in split(mem_text, '\n')) {
		let m = match(line, /^([A-Za-z0-9_()]+):\s+(\d+)/);

		if (!m)
			continue;

		let key = m[1];
		let val = +m[2];

		if (key == 'MemTotal')
			info.total_kb = val;
		else if (key == 'MemAvailable')
			info.available_kb = val;
		else if (key == 'MemFree')
			info.free_kb = val;
		else if (key == 'Buffers')
			info.buffers_kb = val;
		else if (key == 'Cached')
			info.cached_kb = val;
	}

	if (info.available_kb == 0 && info.free_kb > 0)
		info.available_kb = info.free_kb + info.buffers_kb + info.cached_kb;

	let total_mb = info.total_kb / 1024.0;
	let ddr_mb = 128;

	while (ddr_mb < total_mb && ddr_mb < 16384)
		ddr_mb *= 2;

	info.ddr_mb = ddr_mb;
	info.reserved_mb = ddr_mb > total_mb ? int(ddr_mb - total_mb + 0.5) : 0;

	return info;
}

function read_ponctl_fallback(optical) {
	if (!access('/usr/sbin/ponctl', 'x'))
		return;

	let proc = popen('/usr/sbin/ponctl --device pon0 status --json 2>/dev/null', 'r');

	if (!proc)
		return;

	let out = proc.read('all');

	proc.close();

	if (!out)
		return;

	try {
		let snap = json(trim(out));

		if (!snap || !snap.line)
			return;

		optical.available = true;
		optical.configured_mode = snap.line.configured_mode || '';
		optical.active_mode = snap.line.active_mode || '';
		optical.optical_signal = snap.line.optical_signal === true;

		if (snap.registration && snap.registration.onu_state)
			optical.onu_state_name = snap.registration.onu_state;
		if (snap.datapath)
			optical.service_ready = snap.datapath.service_ready === true;

		if (snap.frontend && !snap.frontend.error) {
			optical.diag_ok = true;
			if (snap.frontend.rx_power_dbm != null)
				optical.rx_dbm = +snap.frontend.rx_power_dbm;
			if (snap.frontend.tx_power_dbm != null)
				optical.tx_dbm = +snap.frontend.tx_power_dbm;
			if (snap.frontend.temperature_celsius != null)
				optical.temp_c = +snap.frontend.temperature_celsius;
			if (snap.frontend.voltage_volts != null)
				optical.voltage_v = +snap.frontend.voltage_volts;
		}
	} catch (e) {
	}
}

function read_optical() {
	let optical = {
		available: false,
		configured_mode: '',
		active_mode: '',
		optical_signal: false,
		xgtc_sync: false,
		onu_state: 0,
		onu_state_name: '',
		onu_id_valid: false,
		onu_id: 0,
		service_ready: false,
		diag_ok: false,
		bosa_vendor_name: '',
		bosa_vendor_pn: '',
		temp_raw: null,
		voltage_raw: null,
		tx_bias_raw: null,
		tx_pwr_raw: null,
		rx_pwr_raw: null,
		rx_dbm: null,
		tx_dbm: null,
		temp_c: null,
		voltage_v: null,
		tx_bias_ma: null,
		omci_rx: 0,
		omci_tx: 0
	};

	let text = read_first_text([
		'/sys/kernel/debug/zx279133-xpon/status',
		'/sys/kernel/debug/zx279132-xpon/status'
	]);

	if (!text) {
		read_ponctl_fallback(optical);
		return optical;
	}

	optical.available = true;

	for (let line in split(text, '\n')) {
		let m;

		m = match(line, /^configured_mode:\s*(\S+)/);
		if (m) {
			optical.configured_mode = m[1];
			continue;
		}

		m = match(line, /^active_mode:\s*(\S+)/);
		if (m) {
			optical.active_mode = m[1];
			continue;
		}

		m = match(line, /^optical_signal:\s*(\d+)/);
		if (m) {
			optical.optical_signal = (+m[1]) != 0;
			continue;
		}

		m = match(line, /^bosa_diag_ret:\s*(-?\d+)/);
		if (m) {
			optical.diag_ok = (+m[1]) == 0;
			continue;
		}

		m = match(line, /^bosa_vendor_name:\s*(.*)$/);
		if (m) {
			optical.bosa_vendor_name = trim(m[1]);
			continue;
		}

		m = match(line, /^bosa_vendor_pn:\s*(.*)$/);
		if (m) {
			optical.bosa_vendor_pn = trim(m[1]);
			continue;
		}

		m = match(line, /bosa_temp_raw:\s*(-?\d+)\s+voltage_raw:\s*(\d+)\s+tx_bias_raw:\s*(\d+)\s+tx_pwr_raw:\s*(\d+)\s+rx_pwr_raw:\s*(\d+)/);
		if (m) {
			optical.temp_raw = +m[1];
			optical.voltage_raw = +m[2];
			optical.tx_bias_raw = +m[3];
			optical.tx_pwr_raw = +m[4];
			optical.rx_pwr_raw = +m[5];
			optical.temp_c = optical.temp_raw / 256.0;
			optical.voltage_v = optical.voltage_raw / 10000.0;
			optical.tx_bias_ma = optical.tx_bias_raw * 0.002;
			continue;
		}

		m = match(line, /xgtc_sync:\s*(\d+)/);
		if (m)
			optical.xgtc_sync = (+m[1]) != 0;

		m = match(line, /onu_state:\s*(\d+)\s+onu_id_valid:\s*(\d+)\s+onu_id:\s*(\d+)/);
		if (m) {
			optical.onu_state = +m[1];
			optical.onu_id_valid = (+m[2]) != 0;
			optical.onu_id = +m[3];
			let sm = match(line, /service_ready:\s*(\d+)/);
			if (sm)
				optical.service_ready = (+sm[1]) != 0;
			continue;
		}

		m = match(line, /^omci_rx:\s*(\d+)\s+omci_tx:\s*(\d+)/);
		if (m) {
			optical.omci_rx = +m[1];
			optical.omci_tx = +m[2];
			continue;
		}
	}

	return optical;
}

function read_np() {
	let woe_clk_mhz = read_clk_mhz([
		'/sys/kernel/debug/clk/pon_woe0_wclk/clk_rate',
		'/sys/kernel/debug/clk/pon_woe1_wclk/clk_rate'
	], 500);

	let np = {
		available: false,
		hw_ready: false,
		enabled: false,
		spa_active: false,
		ppu_prog_len: 0,
		ppu_pc_range: '',
		ppu_cores_count: 8,
		ppu_clk_mhz: 1000,
		se_clk_mhz: 500,
		woe_clk_mhz: woe_clk_mhz,
		ppu_en_mask: 0xff,
		ppu_busy_mask: 0,
		chip201_present: false,
		chip201_trunk_10g: false,
		cores: [],
		flows_active: 0,
		flows_max: 2048,
		flows_added: 0,
		flows_deleted: 0,
		flows_failed: 0,
		hash_full: 0,
		hw_bytes_total: 0,
		hw_pkts_total: 0,
		hw_bytes_up: 0,
		hw_pkts_up: 0,
		hw_bytes_dn: 0,
		hw_pkts_dn: 0,
		hw_bytes_lan: 0,
		hw_pkts_lan: 0,
		has_hw_traffic: false,
		ppu_drop: 0,
		ppu_cnt0: 0,
		idm_rx_smct: 0,
		uopc_nomci: 0,
		smmu0_ikey: 0,
		se_stat_vld: 0,
		port_map: {
			'0': 'pon0',
			'5': 'lan1',
			'2': 'lan2',
			'3': 'lan3',
			'4': 'lan4',
			'15': 'cpu',
			'49': 'woe0',
			'50': 'woe1'
		},
		port_hw_bytes: {},
		idm_wifi: {
			available: false,
			enabled: false,
			pool_pages: 0,
			pkts: 0,
			bytes: 0,
			drops: 0,
			band0_pkts: 0,
			band0_bytes: 0,
			band1_pkts: 0,
			band1_bytes: 0
		}
	};

	let text = read_first_text([
		'/sys/kernel/debug/zx279133-np/offload',
		'/sys/kernel/debug/zx279132-np/offload'
	]);

	if (!text)
		return np;

	np.available = true;

	let flows_pos = index(text, '\nactive_flows:');

	if (flows_pos >= 0)
		text = substr(text, 0, flows_pos);
	else if (substr(text, 0, 13) == 'active_flows:')
		text = '';

	let m;

	m = match(text, /hw_ready:\s*(\d+)\s+enabled:\s*(\d+)\s+spa_active:\s*(\d+)\s+ppu_prog_len:\s*(\d+)\s+\(PC\s+([^)]+)\)/);
	if (m) {
		np.hw_ready = (+m[1]) != 0;
		np.enabled = (+m[2]) != 0;
		np.spa_active = (+m[3]) != 0;
		np.ppu_prog_len = +m[4];
		np.ppu_pc_range = m[5];
	}

	m = match(text, /flows_active:\s*(\d+)\s+added:\s*(\d+)\s+deleted:\s*(\d+)\s+failed:\s*(\d+)\s+hash_full:\s*(\d+)/);
	if (m) {
		np.flows_active = +m[1];
		np.flows_added = +m[2];
		np.flows_deleted = +m[3];
		np.flows_failed = +m[4];
		np.hash_full = +m[5];
	}

	m = match(text, /ppu_drop=(\d+)\s+ppu_cnt0=(\d+)\s+idm_rx_smct=(\d+)\s+uopc_nomci=(\d+)\s+smmu0_ikey=(\d+)\s+\S+\s+se_stat_vld=(\d+)/);
	if (m) {
		np.ppu_drop = +m[1];
		np.ppu_cnt0 = +m[2];
		np.idm_rx_smct = +m[3];
		np.uopc_nomci = +m[4];
		np.smmu0_ikey = +m[5];
		np.se_stat_vld = +m[6];
	}

	m = match(text, /hw_traffic:\s*total_bytes=(\d+)\s+total_pkts=(\d+)\s+up_bytes=(\d+)\s+up_pkts=(\d+)\s+dn_bytes=(\d+)\s+dn_pkts=(\d+)\s+lan_bytes=(\d+)\s+lan_pkts=(\d+)/);
	if (m) {
		np.has_hw_traffic = true;
		np.hw_bytes_total = +m[1];
		np.hw_pkts_total = +m[2];
		np.hw_bytes_up = +m[3];
		np.hw_pkts_up = +m[4];
		np.hw_bytes_dn = +m[5];
		np.hw_pkts_dn = +m[6];
		np.hw_bytes_lan = +m[7];
		np.hw_pkts_lan = +m[8];
	}

	for (let line in split(text, '\n')) {
		let pm = match(line, /^port_map:\s*(.+)$/);

		if (pm) {
			np.port_map = {};
			for (let tok in split(trim(pm[1]), /\s+/)) {
				let kv = match(tok, /^(\d+)=([A-Za-z0-9_.-]+)$/);

				if (kv)
					np.port_map[kv[1]] = kv[2];
			}
			continue;
		}

		let pcm = match(line, /^ppu_cluster:\s*cores=(\d+)\s+clk_mhz=(\d+)\s+se_clk_mhz=(\d+)\s+en_mask=(0x[0-9a-fA-F]+|\d+)\s+busy_mask=(0x[0-9a-fA-F]+|\d+)$/);

		if (pcm) {
			np.ppu_cores_count = +pcm[1];
			np.ppu_clk_mhz = +pcm[2];
			np.se_clk_mhz = +pcm[3];
			np.ppu_en_mask = +pcm[4];
			np.ppu_busy_mask = +pcm[5];
			continue;
		}

		let cm = match(line, /^chip201:\s*present=(\d+)\s+soc_pcs_10g=(\d+)/);

		if (cm) {
			np.chip201_present = (+cm[1]) != 0;
			np.chip201_trunk_10g = (+cm[2]) != 0;
			continue;
		}

		let pmm = match(line, /^ppu_me(\d+):\s*in_pkts=(\d+)\s+out_pkts=(\d+)\s+ikey_req=(\d+)\s+hit_pkts=(\d+)$/);

		if (pmm) {
			let id = +pmm[1];

			push(np.cores, {
				id: id,
				enabled: ((np.ppu_en_mask >> id) & 1) != 0,
				busy_now: ((np.ppu_busy_mask >> id) & 1) != 0,
				in_pkts: +pmm[2],
				out_pkts: +pmm[3],
				ikey_req: +pmm[4],
				hit_pkts: +pmm[5]
			});
			continue;
		}

		let phm = match(line, /^port_hw_bytes:\s*(.+)$/);

		if (phm) {
			for (let tok in split(trim(phm[1]), /\s+/)) {
				let kv = match(tok, /^([A-Za-z0-9_.-]+)_(rx|tx)=(\d+)$/);

				if (!kv)
					continue;

				let pname = kv[1];
				let dir = kv[2];
				let val = +kv[3];

				if (!np.port_hw_bytes[pname])
					np.port_hw_bytes[pname] = { rx: 0, tx: 0 };

				np.port_hw_bytes[pname][dir] = val;
			}
			continue;
		}

		let iwm = match(line, /^idm_wifi:\s*enabled=(\d+)\s+pool_pages=(\d+)\s+pkts=(\d+)\s+bytes=(\d+)\s+drops=(\d+)\s+band0_pkts=(\d+)\s+band0_bytes=(\d+)\s+band1_pkts=(\d+)\s+band1_bytes=(\d+)$/);

		if (iwm) {
			np.idm_wifi = {
				available: true,
				enabled: (+iwm[1]) != 0,
				pool_pages: +iwm[2],
				pkts: +iwm[3],
				bytes: +iwm[4],
				drops: +iwm[5],
				band0_pkts: +iwm[6],
				band0_bytes: +iwm[7],
				band1_pkts: +iwm[8],
				band1_bytes: +iwm[9]
			};
		}
	}

	return np;
}

function read_port(name, is_pon, port_hw_bytes, np) {
	let base = '/sys/class/net/' + name;

	if (!access(base, 'r'))
		return null;

	let operstate = read_text(base + '/operstate') || 'unknown';
	let carrier = read_num(base + '/carrier');
	let speed = read_num(base + '/speed');
	let duplex = read_text(base + '/duplex') || '';
	let sys_rx_bytes = read_num(base + '/statistics/rx_bytes');
	let sys_tx_bytes = read_num(base + '/statistics/tx_bytes');
	let rx_dropped = read_num(base + '/statistics/rx_dropped');
	let tx_dropped = read_num(base + '/statistics/tx_dropped');
	let hw = port_hw_bytes[name] || {};
	let hw_rx = hw.rx != null ? hw.rx : 0;
	let hw_tx = hw.tx != null ? hw.tx : 0;
	let sys_rx = sys_rx_bytes != null ? sys_rx_bytes : 0;
	let sys_tx = sys_tx_bytes != null ? sys_tx_bytes : 0;
	let sw_rx, sw_tx, rx_bytes, tx_bytes;

	/*
	 * On zx279132_eth netdevs (lan1..lan4), ndo_get_stats64 already sums
	 * software and NP hardware offloaded counters. On pon0, kernel netdev
	 * stats track only slow-path frames while HW offload lives in port_hw_bytes.
	 */
	if (is_pon) {
		sw_rx = sys_rx;
		sw_tx = sys_tx;
		rx_bytes = sys_rx + hw_rx;
		tx_bytes = sys_tx + hw_tx;
	} else {
		rx_bytes = (sys_rx >= hw_rx) ? sys_rx : hw_rx;
		tx_bytes = (sys_tx >= hw_tx) ? sys_tx : hw_tx;
		sw_rx = (sys_rx >= hw_rx) ? (sys_rx - hw_rx) : sys_rx;
		sw_tx = (sys_tx >= hw_tx) ? (sys_tx - hw_tx) : sys_tx;
	}

	return {
		name: name,
		is_pon: is_pon,
		via_chip201: (np && np.chip201_present === true && np.port_map && np.port_map['5'] == name),
		operstate: operstate,
		carrier: carrier == 1,
		speed: speed != null ? speed : -1,
		duplex: duplex,
		sw_rx_bytes: sw_rx,
		sw_tx_bytes: sw_tx,
		hw_rx_bytes: hw_rx,
		hw_tx_bytes: hw_tx,
		rx_bytes: rx_bytes,
		tx_bytes: tx_bytes,
		rx_dropped: rx_dropped != null ? rx_dropped : 0,
		tx_dropped: tx_dropped != null ? tx_dropped : 0
	};
}

function read_ports(port_hw_bytes, np) {
	let ports = [];
	let seen = {};
	let defaults = [ 'pon0', 'lan1', 'lan2', 'lan3', 'lan4' ];

	for (let name in defaults) {
		let p = read_port(name, name == 'pon0', port_hw_bytes, np);

		if (p) {
			push(ports, p);
			seen[name] = true;
		}
	}

	let entries = lsdir('/sys/class/net') || [];
	let extra = [];

	for (let entry in entries) {
		if (!seen[entry] && match(entry, /^lan\d+$/))
			push(extra, entry);
	}

	sort(extra);

	for (let name in extra) {
		let p = read_port(name, false, port_hw_bytes, np);

		if (p)
			push(ports, p);
	}

	return ports;
}

function read_woe() {
	let woe = {
		available: false,
		is_v2: false,
		ddr_pa: '',
		ddr_size: 0,
		pcie_bar0: '',
		glb_ctrl: '',
		txqm_en: '',
		ring_band: '',
		tkpla_rd: 0,
		tkpla_depth: 0,
		tkpla_wr: 0,
		tkpla_paired: 0,
		engines: []
	};

	let text = read_first_text([
		'/sys/kernel/debug/zx279133-np/woe',
		'/sys/kernel/debug/zx279132-np/woe'
	]);

	if (!text)
		return woe;

	woe.available = true;

	let dm2 = match(text, /woe_ddr:\s*is_v2=(\d+)\s+pa=(\S+)\s+size=(0x[0-9a-fA-F]+|\d+)\s+pcie_bar0=(\S+)/);
	if (dm2) {
		woe.is_v2 = (+dm2[1]) != 0;
		woe.ddr_pa = normalize_hex_addr(dm2[2]);
		woe.ddr_size = +dm2[3];
		woe.pcie_bar0 = dm2[4];
	} else {
		let dm1 = match(text, /woe_ddr:\s*pa=(\S+)\s+size=(0x[0-9a-fA-F]+|\d+)\s+pcie_bar0=(\S+)/);
		if (dm1) {
			woe.ddr_pa = normalize_hex_addr(dm1[1]);
			woe.ddr_size = +dm1[2];
			woe.pcie_bar0 = dm1[3];
		}
	}

	let gm = match(text, /woe2_glb:\s*ctrl=(\S+)\s+rd_by_woe=\S+\s+txqm_en=(\S+)\s+ring_band=(\S+)\s+int_st=\S+\s+tkpla\(rd=(\d+)\/(\d+),wr=(\d+),paired=(\d+)\)/);
	if (gm) {
		woe.is_v2 = true;
		woe.glb_ctrl = gm[1];
		woe.txqm_en = gm[2];
		woe.ring_band = gm[3];
		woe.tkpla_rd = +gm[4];
		woe.tkpla_depth = +gm[5];
		woe.tkpla_wr = +gm[6];
		woe.tkpla_paired = +gm[7];
	}

	let cur = null;

	for (let line in split(text, '\n')) {
		let em2 = match(line, /^WOE(\d+)\(v2\):\s*attached=(\d+)\s+started=(\d+)\s+np_port=(\d+)\s+hw_ring=(\d+)\s+red_qid=(\S+)\s+trigger_pa=(\S+)\s+irq=(\d+)/);
		if (em2) {
			woe.is_v2 = true;
			cur = {
				id: +em2[1],
				attached: (+em2[2]) != 0,
				started: (+em2[3]) != 0,
				np_port: +em2[4],
				hw_ring: +em2[5],
				red_qid: em2[6],
				ctrl: woe.glb_ctrl || '',
				state_900: '',
				trigger_pa: em2[7],
				irq: +em2[8],
				token_start: 0,
				token_end: 0,
				buf_rd: 0,
				buf_wr: 0,
				depth: 0,
				tok_rd: 0,
				tok_wr: 0,
				txd_rd: 0,
				txd_wr: 0,
				cpu_rd: 0,
				cpu_wr: 0,
				wifi_rd: 0,
				wifi_wr: 0,
				hw_tx_done: 0,
				cpu_tx_done: 0,
				tokens_freed: 0,
				tkpla_miss: 0,
				cpu_kicks: 0
			};
			push(woe.engines, cur);
			continue;
		}

		let em1 = match(line, /^WOE(\d+):\s*attached=(\d+)\s+started=(\d+)\s+np_port=(\d+)\s+ctrl=(\S+)\s+state_900=(\S+)\s+trigger_pa=(\S+)\s+irq=(\d+)/);
		if (em1) {
			cur = {
				id: +em1[1],
				attached: (+em1[2]) != 0,
				started: (+em1[3]) != 0,
				np_port: +em1[4],
				hw_ring: +em1[1],
				red_qid: '',
				ctrl: em1[5],
				state_900: em1[6],
				trigger_pa: em1[7],
				irq: +em1[8],
				token_start: 0,
				token_end: 0,
				buf_rd: 0,
				buf_wr: 0,
				depth: 0,
				tok_rd: 0,
				tok_wr: 0,
				txd_rd: 0,
				txd_wr: 0,
				cpu_rd: 0,
				cpu_wr: 0,
				wifi_rd: 0,
				wifi_wr: 0,
				hw_tx_done: 0,
				cpu_tx_done: 0,
				tokens_freed: 0,
				tkpla_miss: 0,
				cpu_kicks: 0
			};
			push(woe.engines, cur);
			continue;
		}

		if (!cur)
			continue;

		let tm = match(line, /tokens=(\d+)\.\.(\d+)\s+(idm_bp|buf_ring)\(rd=(\d+),wr=(\d+)\/(\d+)\)\s+token_ring\(rd=(\d+),wr=(\d+)\/\d+\)\s+woe_txd\(rd=(\d+),wr=(\d+)\/\d+\)/);
		if (tm) {
			cur.token_start = +tm[1];
			cur.token_end = +tm[2];
			cur.buf_rd = +tm[4];
			cur.buf_wr = +tm[5];
			cur.depth = +tm[6];
			cur.tok_rd = +tm[7];
			cur.tok_wr = +tm[8];
			cur.txd_rd = +tm[9];
			cur.txd_wr = +tm[10];
			continue;
		}

		let rm = match(line, /cpu_dmad\(rd=(\d+),wr=(\d+),sw_wr=\d+\)\s+wifi_dmad\(rd=(\d+),wr=(\d+),sw_rd=\d+\)/);
		if (rm) {
			cur.cpu_rd = +rm[1];
			cur.cpu_wr = +rm[2];
			cur.wifi_rd = +rm[3];
			cur.wifi_wr = +rm[4];
			continue;
		}

		let sm2 = match(line, /stats:\s*hw_tx_done=(\d+)\s+cpu_tx_done=(\d+)\s+tokens_freed=(\d+)\s+tkpla_miss=(\d+)\s+cpu_kicks=(\d+)/);
		if (sm2) {
			cur.hw_tx_done = +sm2[1];
			cur.cpu_tx_done = +sm2[2];
			cur.tokens_freed = +sm2[3];
			cur.tkpla_miss = +sm2[4];
			cur.cpu_kicks = +sm2[5];
			continue;
		}

		let sm1 = match(line, /stats:\s*hw_tx_done=(\d+)\s+cpu_tx_done=(\d+)\s+tokens_freed=(\d+)\s+cpu_kicks=(\d+)/);
		if (sm1) {
			cur.hw_tx_done = +sm1[1];
			cur.cpu_tx_done = +sm1[2];
			cur.tokens_freed = +sm1[3];
			cur.cpu_kicks = +sm1[4];
		}
	}

	return woe;
}

const methods = {
	status: {
		call: function() {
			let np = read_np();

			return {
				uptime: read_uptime(),
				cpu: read_cpu(),
				memory: read_memory(),
				optical: read_optical(),
				np: np,
				woe: read_woe(),
				ports: read_ports(np.port_hw_bytes, np)
			};
		}
	}
};

return { 'luci.zx279133-hw': methods };
