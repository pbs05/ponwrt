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

function read_uptime() {
	let text = read_text('/proc/uptime');

	if (!text)
		return null;

	let parts = split(text, /\s+/);

	return length(parts) > 0 ? +parts[0] : null;
}

function read_cpu() {
	let model = read_text('/proc/device-tree/model') || 'ZTE ZX279131';
	let compat = read_text('/proc/device-tree/compatible') || '';
	let soc = 'ZX279131';

	if (index(compat, 'zx279133') >= 0)
		soc = 'ZX279133';
	else if (index(compat, 'zx279132') >= 0)
		soc = 'ZX279132';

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

	return {
		model: model,
		soc: soc,
		load: load,
		total: total,
		cores: cores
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
		onu_state: 0,
		onu_state_name: '',
		onu_id_valid: false,
		onu_id: 0,
		service_ready: false,
		diag_ok: false,
		temp_raw: null,
		voltage_raw: null,
		tx_bias_raw: null,
		tx_pwr_raw: null,
		rx_pwr_raw: null,
		rx_dbm: null,
		tx_dbm: null,
		temp_c: null,
		voltage_v: null
	};

	let text = readfile('/sys/kernel/debug/zx279131-xpon/status');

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

		m = match(line, /bosa_temp_raw:\s*(-?\d+)\s+voltage_raw:\s*(\d+)\s+tx_bias_raw:\s*(\d+)\s+tx_pwr_raw:\s*(\d+)\s+rx_pwr_raw:\s*(\d+)/);
		if (m) {
			optical.temp_raw = +m[1];
			optical.voltage_raw = +m[2];
			optical.tx_bias_raw = +m[3];
			optical.tx_pwr_raw = +m[4];
			optical.rx_pwr_raw = +m[5];
			optical.temp_c = optical.temp_raw / 256.0;
			optical.voltage_v = optical.voltage_raw / 10000.0;
			continue;
		}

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
	}

	return optical;
}

function read_port(name, is_pon) {
	let base = '/sys/class/net/' + name;

	if (!access(base, 'r'))
		return null;

	let operstate = read_text(base + '/operstate') || 'unknown';
	let carrier = read_num(base + '/carrier');
	let speed = read_num(base + '/speed');
	let duplex = read_text(base + '/duplex') || '';
	let rx_bytes = read_num(base + '/statistics/rx_bytes');
	let tx_bytes = read_num(base + '/statistics/tx_bytes');
	let rx_dropped = read_num(base + '/statistics/rx_dropped');
	let tx_dropped = read_num(base + '/statistics/tx_dropped');

	return {
		name: name,
		is_pon: is_pon,
		operstate: operstate,
		carrier: carrier == 1,
		speed: speed != null ? speed : -1,
		duplex: duplex,
		rx_bytes: rx_bytes != null ? rx_bytes : 0,
		tx_bytes: tx_bytes != null ? tx_bytes : 0,
		rx_dropped: rx_dropped != null ? rx_dropped : 0,
		tx_dropped: tx_dropped != null ? tx_dropped : 0
	};
}

function read_ports() {
	let ports = [];
	let seen = {};
	let defaults = [ 'pon0', 'lan1', 'lan2', 'lan3', 'lan4' ];

	for (let name in defaults) {
		let p = read_port(name, name == 'pon0');

		if (p) {
			push(ports, p);
			seen[name] = true;
		}
	}

	/* Auto-discover extra lan* interfaces if a board has more than 4 LAN ports */
	let entries = lsdir('/sys/class/net') || [];
	let extra = [];

	for (let entry in entries) {
		if (!seen[entry] && match(entry, /^lan\d+$/))
			push(extra, entry);
	}

	sort(extra);

	for (let name in extra) {
		let p = read_port(name, false);

		if (p)
			push(ports, p);
	}

	return ports;
}

function read_pp() {
	let pp = {
		available: false,
		enabled: false,
		hw_cla_active: false,
		ext_ddr_enabled: false,
		idm_ready: false,
		flows_active: 0,
		flows_sram: 0,
		flows_ext: 0,
		flows_ext_max: 0,
		flows_added: 0,
		flows_deleted: 0,
		flows_failed: 0,
		hw_bytes_total: 0,
		hw_bytes_up: 0,
		hw_bytes_dn: 0,
		has_dir_bytes: false,
		cla_up_fwd: 0,
		cla_up_trap: 0,
		cla_up_drop: 0,
		cla_dn_fwd: 0,
		cla_dn_trap: 0,
		cla_dn_drop: 0,
		bmu_free0: '',
		up_wifi_flows: 0,
		idm_rx_pkts: 0,
		idm_rx_bytes: 0,
		idm_rx_drops: 0,
		idm_tx_pkts: 0,
		idm_tx_bytes: 0,
		idm_tx_drops: 0,
		wifi_slots: []
	};

	let text = readfile('/sys/kernel/debug/zx279131-pp/offload');

	if (!text)
		return pp;

	pp.available = true;

	let m;

	m = match(text, /enabled:\s*(\d+)\s+hw_cla_active:\s*(\d+)/);
	if (m) {
		pp.enabled = (+m[1]) != 0;
		pp.hw_cla_active = (+m[2]) != 0;
	}

	m = match(text, /cla_up_cnt:\s*fwd=(\d+)\s+trap=(\d+)\s+drop=(\d+)\s+cla_dn_cnt:\s*fwd=(\d+)\s+trap=(\d+)\s+drop=(\d+)/);
	if (m) {
		pp.cla_up_fwd = +m[1];
		pp.cla_up_trap = +m[2];
		pp.cla_up_drop = +m[3];
		pp.cla_dn_fwd = +m[4];
		pp.cla_dn_trap = +m[5];
		pp.cla_dn_drop = +m[6];
	}

	m = match(text, /bmu_free0=(0x[0-9a-fA-F]+)/);
	if (m)
		pp.bmu_free0 = m[1];

	m = match(text, /flows_active:\s*(\d+)/);
	if (m)
		pp.flows_active = +m[1];

	m = match(text, /\(sram=(\d+)\s+ext=(\d+)\/(\d+)\)/);
	if (m) {
		pp.flows_sram = +m[1];
		pp.flows_ext = +m[2];
		pp.flows_ext_max = +m[3];
	} else {
		pp.flows_sram = pp.flows_active;
	}

	m = match(text, /added:\s*(\d+)/);
	if (m)
		pp.flows_added = +m[1];

	m = match(text, /deleted:\s*(\d+)/);
	if (m)
		pp.flows_deleted = +m[1];

	m = match(text, /failed:\s*(\d+)/);
	if (m)
		pp.flows_failed = +m[1];

	m = match(text, /hw_bytes_total:\s*(\d+)/);
	if (m)
		pp.hw_bytes_total = +m[1];

	let m_up = match(text, /hw_bytes_up:\s*(\d+)/);
	let m_dn = match(text, /hw_bytes_dn:\s*(\d+)/);
	if (m_up && m_dn) {
		pp.hw_bytes_up = +m_up[1];
		pp.hw_bytes_dn = +m_dn[1];
		pp.has_dir_bytes = true;
	}

	m = match(text, /ext_ddr:\s*enabled=(\d+)/);
	if (m)
		pp.ext_ddr_enabled = (+m[1]) != 0;

	m = match(text, /idm_ready:\s*(\d+)\s+up_wifi_flows:\s*(-?\d+)\s+idm_rx:\s*pkts=(-?\d+)\s+bytes=(-?\d+)\s+drops=(-?\d+)\s+unmapped=(-?\d+)\s+idm_tx:\s*pkts=(-?\d+)\s+bytes=(-?\d+)\s+drops=(-?\d+)/);
	if (m) {
		pp.idm_ready = (+m[1]) != 0;
		pp.up_wifi_flows = +m[2];
		pp.idm_rx_pkts = +m[3];
		pp.idm_rx_bytes = +m[4];
		pp.idm_rx_drops = +m[5];
		pp.idm_tx_pkts = +m[7];
		pp.idm_tx_bytes = +m[8];
		pp.idm_tx_drops = +m[9];
	}

	let in_wifi_slots = false;

	for (let line in split(text, '\n')) {
		if (line == 'wifi_slots:') {
			in_wifi_slots = true;
			continue;
		}
		if (!in_wifi_slots)
			continue;
		if (!match(line, /^\s+/)) {
			in_wifi_slots = false;
			continue;
		}
		let sm = match(line, /^\s*\[(\d+)\]\s+name=(\S+)\s+ifindex=(\d+)\s+port=(0x[0-9a-fA-F]+)\s+essid=(0x[0-9a-fA-F]+).*indr_bound=(\d+)\s+hook=(\d+)/);

		if (sm) {
			push(pp.wifi_slots, {
				slot: +sm[1],
				name: sm[2],
				ifindex: +sm[3],
				port: sm[4],
				essid: sm[5],
				indr_bound: (+sm[6]) != 0,
				hook: (+sm[7]) != 0
			});
		}
	}

	return pp;
}

const methods = {
	status: {
		call: function() {
			return {
				uptime: read_uptime(),
				cpu: read_cpu(),
				memory: read_memory(),
				optical: read_optical(),
				ports: read_ports(),
				pp: read_pp()
			};
		}
	}
};

return { 'luci.zx279131-hw': methods };
