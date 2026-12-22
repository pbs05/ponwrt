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

function read_zx279132_pvt_fallback() {
	let compat = readfile('/proc/device-tree/compatible') || '';

	if (index(compat, 'zx279132') < 0 || !access('/sbin/devmem', 'x'))
		return null;

	let cmd = 'ef=$(/sbin/devmem 0x14f11044 32 2>/dev/null); ' +
		't25=$((ef & 0xfff)); t75=$(((ef >> 12) & 0xfff)); ' +
		'd=$(/sbin/devmem 0x00600104 32 2>/dev/null); ' +
		'if [ -z "$d" ] || [ $((d & 0x1000)) -eq 0 ]; then ' +
		'  clk=$(/sbin/devmem 0x10e10040 32 2>/dev/null); ' +
		'  [ -n "$clk" ] && [ $((clk & 1)) -eq 0 ] && /sbin/devmem 0x10e10040 32 $((clk | 1)) >/dev/null 2>&1; ' +
		'  vref=0; [ "$t25" -gt 0 ] && [ "$t75" -gt 0 ] && vref=$(((ef >> 24) & 0xf)); ' +
		'  /sbin/devmem 0x00600100 32 0x0 >/dev/null 2>&1; ' +
		'  sleep 1; ' +
		'  /sbin/devmem 0x00600100 32 $((0x307 | (vref << 3))) >/dev/null 2>&1; ' +
		'  sleep 1; ' +
		'  d=$(/sbin/devmem 0x00600104 32 2>/dev/null); ' +
		'fi; ' +
		'[ -n "$d" ] && [ $((d & 0x1000)) -ne 0 ] && printf "%u %u %u\\n" "$((d & 0xfff))" "$t25" "$t75"';

	let proc = popen(cmd, 'r');

	if (!proc)
		return null;

	let out = proc.read('all');

	proc.close();

	if (!out)
		return null;

	let m = match(trim(out), /^(\d+)\s+(\d+)\s+(\d+)$/);

	if (!m)
		return null;

	let dout = +m[1];
	let t25 = +m[2];
	let t75 = +m[3];

	if (dout <= 0)
		return null;

	let temp_c;

	if (t25 > 0 && t75 > t25) {
		temp_c = 25.0 + ((dout - t25) * 50.0) / (t75 - t25);
	} else {
		let bias = (t25 > 0) ? (t25 * 10000 - 681240) : 27330000;
		temp_c = ((dout * 10000 - bias) / 24330.0) - 2.0;
	}

	if (temp_c < -40.0 || temp_c > 135.0)
		return null;

	return temp_c;
}

function read_temps() {
	let temps = [];
	let has_cpu = false;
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

		if (is_cpu)
			has_cpu = true;

		push(temps, {
			label: is_cpu ? 'CPU' : ztype,
			temp_c: raw / 1000.0,
			kind: is_cpu ? 'cpu' : 'thermal'
		});
	}

	if (!has_cpu) {
		let fb = read_zx279132_pvt_fallback();

		if (fb != null) {
			push(temps, {
				label: 'CPU',
				temp_c: fb,
				kind: 'cpu'
			});
		}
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
	let model = read_text('/proc/device-tree/model') || 'ZTE ZX279132';
	let compat = read_text('/proc/device-tree/compatible') || '';
	let soc = 'ZX279132';

	if (index(compat, 'zx279133') >= 0)
		soc = 'ZX279133';
	else if (index(compat, 'zx279131') >= 0)
		soc = 'ZX279131';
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

	let text = readfile('/sys/kernel/debug/zx279132-xpon/status');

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
		if (m) {
			optical.xgtc_sync = (+m[1]) != 0;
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

		m = match(line, /^omci_rx:\s*(\d+)\s+omci_tx:\s*(\d+)/);
		if (m) {
			optical.omci_rx = +m[1];
			optical.omci_tx = +m[2];
			continue;
		}
	}

	return optical;
}

function read_zx279132_ppu_fallback(np) {
	let compat = readfile('/proc/device-tree/compatible') || '';

	if (index(compat, 'zx279132') < 0 || !access('/sbin/devmem', 'x'))
		return;

	let cmd = 'en=$(/sbin/devmem 0x18090008 32 2>/dev/null); ' +
		'busy=$(/sbin/devmem 0x18090018 32 2>/dev/null); ' +
		'[ -z "$en" ] && exit 0; ' +
		'printf "C %u %u\\n" "$((en & 0xff))" "$((${busy:-0} & 0xff))"; ' +
		'for m in 0 1 2 3 4 5 6 7; do ' +
		'  in_lo=$(/sbin/devmem $((0x18092320 + m * 8)) 32 2>/dev/null); ' +
		'  in_hi=$(/sbin/devmem $((0x18092324 + m * 8)) 32 2>/dev/null); ' +
		'  out_lo=$(/sbin/devmem $((0x180923e0 + m * 8)) 32 2>/dev/null); ' +
		'  out_hi=$(/sbin/devmem $((0x180923e4 + m * 8)) 32 2>/dev/null); ' +
		'  ik_lo=$(/sbin/devmem $((0x18092110 + m * 64)) 32 2>/dev/null); ' +
		'  ik_hi=$(/sbin/devmem $((0x18092114 + m * 64)) 32 2>/dev/null); ' +
		'  st_lo=$(/sbin/devmem $((0x18092118 + m * 64)) 32 2>/dev/null); ' +
		'  st_hi=$(/sbin/devmem $((0x1809211c + m * 64)) 32 2>/dev/null); ' +
		'  printf "M %d %u %u %u %u %u %u %u %u\\n" "$m" ' +
		'    "${in_hi:-0}" "${in_lo:-0}" "${out_hi:-0}" "${out_lo:-0}" ' +
		'    "${ik_hi:-0}" "${ik_lo:-0}" "${st_hi:-0}" "${st_lo:-0}"; ' +
		'done';

	let proc = popen(cmd, 'r');

	if (!proc)
		return;

	let out = proc.read('all');

	proc.close();

	if (!out)
		return;

	for (let line in split(out, '\n')) {
		let cm = match(line, /^C\s+(\d+)\s+(\d+)$/);

		if (cm) {
			np.ppu_en_mask = +cm[1];
			np.ppu_busy_mask = +cm[2];
			continue;
		}

		let mm = match(line, /^M\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)$/);

		if (mm) {
			let id = +mm[1];

			push(np.cores, {
				id: id,
				enabled: ((np.ppu_en_mask >> id) & 1) != 0,
				busy_now: ((np.ppu_busy_mask >> id) & 1) != 0,
				in_pkts: (+mm[2]) * 4294967296 + (+mm[3]),
				out_pkts: (+mm[4]) * 4294967296 + (+mm[5]),
				ikey_req: (+mm[6]) * 4294967296 + (+mm[7]),
				hit_pkts: (+mm[8]) * 4294967296 + (+mm[9])
			});
		}
	}
}

function read_np() {
	let np = {
		available: false,
		hw_ready: false,
		enabled: false,
		spa_active: false,
		ppu_prog_len: 0,
		ppu_pc_range: '',
		ppu_cores_count: 8,
		ppu_clk_mhz: 900,
		se_clk_mhz: 500,
		ppu_en_mask: 0xff,
		ppu_busy_mask: 0,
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
			'6': 'lan1',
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

	let text = readfile('/sys/kernel/debug/zx279132-np/offload');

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

	if (length(np.cores) == 0 && np.hw_ready)
		read_zx279132_ppu_fallback(np);

	return np;
}

function read_port(name, is_pon, port_hw_bytes) {
	let base = '/sys/class/net/' + name;

	if (!access(base, 'r'))
		return null;

	let operstate = read_text(base + '/operstate') || 'unknown';
	let carrier = read_num(base + '/carrier');
	let speed = read_num(base + '/speed');
	let duplex = read_text(base + '/duplex') || '';
	let sw_rx_bytes = read_num(base + '/statistics/rx_bytes');
	let sw_tx_bytes = read_num(base + '/statistics/tx_bytes');
	let rx_dropped = read_num(base + '/statistics/rx_dropped');
	let tx_dropped = read_num(base + '/statistics/tx_dropped');
	let hw = port_hw_bytes[name] || {};
	let hw_rx_bytes = hw.rx != null ? hw.rx : 0;
	let hw_tx_bytes = hw.tx != null ? hw.tx : 0;
	let sw_rx = sw_rx_bytes != null ? sw_rx_bytes : 0;
	let sw_tx = sw_tx_bytes != null ? sw_tx_bytes : 0;

	return {
		name: name,
		is_pon: is_pon,
		operstate: operstate,
		carrier: carrier == 1,
		speed: speed != null ? speed : -1,
		duplex: duplex,
		sw_rx_bytes: sw_rx,
		sw_tx_bytes: sw_tx,
		hw_rx_bytes: hw_rx_bytes,
		hw_tx_bytes: hw_tx_bytes,
		rx_bytes: sw_rx + hw_rx_bytes,
		tx_bytes: sw_tx + hw_tx_bytes,
		rx_dropped: rx_dropped != null ? rx_dropped : 0,
		tx_dropped: tx_dropped != null ? tx_dropped : 0
	};
}

function read_ports(port_hw_bytes) {
	let ports = [];
	let seen = {};
	let defaults = [ 'pon0', 'lan1', 'lan2', 'lan3', 'lan4' ];

	for (let name in defaults) {
		let p = read_port(name, name == 'pon0', port_hw_bytes);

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
		let p = read_port(name, false, port_hw_bytes);

		if (p)
			push(ports, p);
	}

	return ports;
}

function read_woe() {
	let woe = {
		available: false,
		ddr_pa: '',
		ddr_size: 0,
		pcie_bar0: '',
		engines: []
	};

	let text = readfile('/sys/kernel/debug/zx279132-np/woe');

	if (!text)
		return woe;

	woe.available = true;

	let dm = match(text, /woe_ddr:\s*pa=(\S+)\s+size=(0x[0-9a-fA-F]+|\d+)\s+pcie_bar0=(\S+)/);
	if (dm) {
		woe.ddr_pa = dm[1];
		woe.ddr_size = +dm[2];
		woe.pcie_bar0 = dm[3];
	}

	let cur = null;

	for (let line in split(text, '\n')) {
		let em = match(line, /^WOE(\d+):\s*attached=(\d+)\s+started=(\d+)\s+np_port=(\d+)\s+ctrl=(\S+)\s+state_900=(\S+)\s+trigger_pa=(\S+)\s+irq=(\d+)/);
		if (em) {
			cur = {
				id: +em[1],
				attached: (+em[2]) != 0,
				started: (+em[3]) != 0,
				np_port: +em[4],
				ctrl: em[5],
				state_900: em[6],
				trigger_pa: em[7],
				irq: +em[8],
				token_start: 0,
				token_end: 0,
				depth: 0,
				buf_rd: 0,
				buf_wr: 0,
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
				cpu_kicks: 0
			};
			push(woe.engines, cur);
			continue;
		}

		if (!cur)
			continue;

		let tm = match(line, /tokens=(\d+)\.\.(\d+)\s+buf_ring\(rd=(\d+),wr=(\d+)\/(\d+)\)\s+token_ring\(rd=(\d+),wr=(\d+)\/\d+\)\s+woe_txd\(rd=(\d+),wr=(\d+)\/\d+\)/);
		if (tm) {
			cur.token_start = +tm[1];
			cur.token_end = +tm[2];
			cur.buf_rd = +tm[3];
			cur.buf_wr = +tm[4];
			cur.depth = +tm[5];
			cur.tok_rd = +tm[6];
			cur.tok_wr = +tm[7];
			cur.txd_rd = +tm[8];
			cur.txd_wr = +tm[9];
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

		let sm = match(line, /stats:\s*hw_tx_done=(\d+)\s+cpu_tx_done=(\d+)\s+tokens_freed=(\d+)\s+cpu_kicks=(\d+)/);
		if (sm) {
			cur.hw_tx_done = +sm[1];
			cur.cpu_tx_done = +sm[2];
			cur.tokens_freed = +sm[3];
			cur.cpu_kicks = +sm[4];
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
				ports: read_ports(np.port_hw_bytes)
			};
		}
	}
};

return { 'luci.zx279132-hw': methods };
