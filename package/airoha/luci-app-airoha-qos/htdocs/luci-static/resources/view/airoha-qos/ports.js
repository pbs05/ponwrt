// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require dom';
'require form';
'require uci';
'require view';
'require airoha-qos.common as qos';
'require airoha-qos.npu_hook as npuHook';

return view.extend({
	load: function() {
		return uci.load('airoha_qos');
	},

	render: function() {
		var liveMount = E('div');
		var npuBadgeMount = E('span', { style: 'display:inline-flex;align-items:center' });
		var refreshNpuBadge = npuHook.mountBadge(npuBadgeMount, ['sqm', 'sqm_dl'], _('OpenNPU SQM'));

		function formatShaperRate(eg) {
			if (eg && eg.rate_kbps > 0) {
				if (eg.rate_kbps >= 1000000 && eg.rate_kbps % 1000000 === 0)
					return (eg.rate_kbps / 1000000) + ' Gbps';
				if (eg.rate_kbps >= 1000) {
					var mbps = eg.rate_kbps / 1000;
					return (eg.rate_kbps % 1000 === 0 ? mbps.toFixed(0) : mbps.toFixed(1).replace(/\.0$/, '')) + ' Mbps';
				}
				return eg.rate_kbps + ' kbps';
			}
			return (eg && eg.rate) ? eg.rate : '';
		}

		function formatEgressState(eg, hwCap) {
			if (!eg)
				return _('Unlimited');
			if (eg.mode === 'no_tc')
				return _('tc not installed');
			var swTag = (hwCap === false) ? (' · ' + _('SW fallback (update kernel for HW shaper)')) : '';
			if (eg.mode === 'tbf+ets')
				return ((hwCap === false)
					? _('8-VoQ ETS (%d SP + WRR) + Shaper %s').format(eg.strict || 0, formatShaperRate(eg)) + swTag
					: _('8-VoQ ETS (%d SP + WRR) + HW Shaper %s').format(eg.strict || 0, formatShaperRate(eg)));
			if (eg.mode === 'tbf+sp')
				return ((hwCap === false)
					? _('8-VoQ Strict Priority + Shaper %s').format(formatShaperRate(eg)) + swTag
					: _('8-VoQ Strict Priority + HW Shaper %s').format(formatShaperRate(eg)));
			if (eg.mode === 'tbf')
				return ((hwCap === false)
					? _('Shaper %s (burst %s)').format(formatShaperRate(eg), eg.burst || '64Kb') + swTag
					: _('HW Shaper %s (burst %s)').format(formatShaperRate(eg), eg.burst || '64Kb'));
			if (eg.mode === 'sp')
				return _('8-VoQ Strict Priority');
			if (eg.mode === 'ets')
				return _('8-VoQ ETS (%d SP + WRR)').format(eg.strict || 0);
			return _('Unlimited');
		}

		function renderLive(data) {
			var ports = data.ni_ports || [];
			var hwShaperCap = (data.hw_shaper_cascade !== false);
			var ar = data.autorate || {};

			var arCard = qos.card(_('RTT Autorate Dynamic Shaper Telemetry'),
				qos.badge(ar.running ? _('%s · %s').format(ar.state || 'running', ar.backend || 'auto') : _('Disabled / Standby'), ar.running ? 'good' : ''),
				[
					E('div', { class: 'aq-kpi' }, [
						ar.running ? qos.formatKbpsLimit(ar.rate_kbps) : _('Autorate Not Running')
					]),
					E('p', { class: 'aq-note' }, [
						ar.running
							? _('Reflector %s · Current RTT %sms · Baseline %sms · Δ +%sms · Range [%s .. %s]').format(
								ar.reflector || '—', ar.rtt_ms != null ? ar.rtt_ms : '—',
								ar.baseline_ms != null ? ar.baseline_ms : '—', ar.delta_ms != null ? ar.delta_ms : '0',
								qos.formatKbpsLimit(ar.min_kbps), qos.formatKbpsLimit(ar.max_kbps))
							: _('Monitors reflector ping ΔRTT and automatically adapts OpenNPU FQ-CoDel (preferred) or WAN TBF shaping rate (preserving child 8-VoQ ETS) to eliminate ISP variable-rate bufferbloat.')
					])
				]
			);

			var rows = ports.map(function(p) {
				var eg = p.egress_info || { mode: 'none' };
				var ig = p.ingress_info || { mode: 'none' };
				var egText = formatEgressState(eg, hwShaperCap);
				var igText = ig.mode === 'police' ? _('HW Police %s').format(ig.rate) : _('Unlimited');
				return E('tr', {}, [
					E('td', { class: 'aq-mono' }, [E('strong', {}, [p.device])]),
					E('td', {}, [qos.badge(p.carrier ? (p.speed ? _('%d Mbps').format(p.speed) : _('Link Up')) : _('No Link'), p.carrier ? 'good' : '')]),
					E('td', {}, [egText]),
					E('td', {}, [igText])
				]);
			});

			var portCard = qos.card(_('Live NI Hardware Port Queueing & Shaping'), qos.badge(_('%d ports').format(ports.length), 'info'), [
				E('div', { class: 'aq-table-wrap' }, [
					E('table', { class: 'aq-table' }, [
						E('thead', {}, [E('tr', {}, [
							E('th', {}, [_('Interface')]),
							E('th', {}, [_('Link Speed')]),
							E('th', {}, [_('Egress 8-VoQ / Shaper')]),
							E('th', {}, [_('Ingress Policer')])
						])]),
						E('tbody', {}, rows)
					])
				])
			]);

			var shaperTipCard = qos.card(
				_('Hardware Port Shaper + 8-VoQ Usage Advice'),
				hwShaperCap
					? qos.badge(_('Recommended for Ethernet WAN'), 'warn')
					: qos.badge(_('Kernel Update Needed for HW Cascade'), 'err'),
				[
					!hwShaperCap ? E('div', { class: 'aq-note', style: 'margin-bottom:10px;padding:8px 10px;border-radius:6px;border:1px solid rgba(245,54,92,.45);background:rgba(245,54,92,.10)' }, [
						E('strong', {}, [_('Legacy kernel detected:')]), ' ',
						_('Current kernel does not expose /sys/kernel/debug/airoha_qos/shaper. Single-qdisc 8-VoQ ETS/SP continues working normally in hardware; hardware port shaper + 8-VoQ cascade offload requires updating the Airoha AN7581 kernel driver.')
					]) : null,
					E('ul', { class: 'aq-note', style: 'margin:0;padding-left:18px;line-height:1.8' }, [
						E('li', {}, [
							E('strong', {}, [_('Recommended when using an Ethernet port (lan1–lan4) as WAN:')]), ' ',
							_('When an upstream ONT in bridge mode connects to an Ethernet WAN port on this device, enable the egress hardware port shaper (90%–95% of contracted bandwidth) to pull the congestion bottleneck back into the local 8-VoQ hardware queues without breaking PPE2 hardware flow offload.')
						]),
						E('li', {}, [
							E('strong', {}, [_('Direct PON optical WAN (pon0):')]), ' ',
							_('Upstream traffic is already co-scheduled by OLT DBA grants and the on-chip PUC 8-VoQ queues, so keep 0 (unlimited) in normal use. Only enable on demand if measured ISP burst buffering causes jitter, or on LAN ports to actively cap downstream bufferbloat.')
						]),
						E('li', {}, [
							E('strong', {}, [_('Default policy:')]), ' ',
							_('All ports default to 0 (unlimited). Entering a non-zero rate cascades hardware port shaping with 8-VoQ ETS/SP (QDMA on Ethernet ports, PUC aggregate shaper on pon0) and supports hitless online rate changes.')
						])
					])
				]
			);

			dom.content(liveMount, [arCard, portCard, shaperTipCard]);
		}

		var m = new form.Map('airoha_qos');

		/* Section 1: RTT Autorate Configuration */
		var sAr = m.section(form.NamedSection, 'autorate', 'autorate', _('RTT Autorate Dynamic Shaping Daemon'));
		sAr.addremove = false;
		sAr.anonymous = false;

		var o = sAr.option(form.Flag, 'enabled', _('Enable RTT Autorate Daemon'),
			_('Runs lightweight procd-managed latency probes (<0.3% CPU) and scales uplink shaping rate down during latency spikes and back up when clean.'));
		o.default = '0'; o.rmempty = false;

		o = sAr.option(form.ListValue, 'target_mode', _('Shaping Backend'));
		o.value('auto', _('Auto (Prefer OpenNPU FQ-CoDel, fallback to tc TBF)'));
		o.value('pe_fq', _('OpenNPU Coprocessor FQ-CoDel Only'));
		o.value('tc_tbf', _('NI Port tc TBF Only'));
		o.default = 'auto'; o.rmempty = false;

		o = sAr.option(form.Value, 'wan_dev', _('Fallback WAN Device'));
		o.default = 'pon0';

		o = sAr.option(form.Value, 'reflectors', _('Ping Reflectors (space-separated)'));
		o.default = '223.5.5.5 119.29.29.29 114.114.114.114';

		o = sAr.option(form.Value, 'interval_ms', _('Probe Interval (ms)'));
		o.datatype = 'range(200,5000)'; o.default = '500';

		o = sAr.option(form.Value, 'up_min_kbps', _('Minimum Rate Floor (kbps)'));
		o.datatype = 'range(1000,10000000)'; o.default = '30000';

		o = sAr.option(form.Value, 'up_base_kbps', _('Starting Base Rate (kbps)'));
		o.datatype = 'range(1000,10000000)'; o.default = '100000';

		o = sAr.option(form.Value, 'up_max_kbps', _('Maximum Rate Ceiling (kbps)'));
		o.datatype = 'range(1000,10000000)'; o.default = '150000';

		o = sAr.option(form.Value, 'rtt_low_ms', _('Clean ΔRTT Threshold (ms, ramp up)'));
		o.datatype = 'range(1,200)'; o.default = '10';

		o = sAr.option(form.Value, 'rtt_high_ms', _('Congestion ΔRTT Threshold (ms, step down)'));
		o.datatype = 'range(5,500)'; o.default = '25';

		/* Section 2: Per-Port Hardware Queueing & Shaping */
		var sPort = m.section(form.GridSection, 'port', _('Hardware Port 8-VoQ Scheduler & Rate Shaping'),
			_('Hardware port egress shaper can coexist with 8-VoQ ETS/SP without disabling PPE2 offload. Recommended mainly when using an Ethernet port (lan1–lan4) as WAN (90%–95% of contracted bandwidth); keep 0 (unlimited) for direct PON WAN unless ISP burst buffering causes jitter.'));
		sPort.addremove = true;
		sPort.anonymous = true;

		/*
		 * Keep rmempty=false and forcewrite=true on port scheduling fields whose
		 * UI defaults differ from bare-section fallbacks so saving a rate-only edit
		 * never causes LuCI form.js to unset enabled / egress_mode / strict_bands.
		 */
		o = sPort.option(form.Flag, 'enabled', _('Enabled'));
		o.default = '1'; o.rmempty = false; o.forcewrite = true; o.editable = true;

		o = sPort.option(form.ListValue, 'device', _('NI Port'));
		['lan1', 'lan2', 'lan3', 'lan4', 'eth0', 'wan', 'pon0'].forEach(function(d) { o.value(d, d); });
		o.rmempty = false;
		o.validate = function(section_id, value) {
			var val = String(value || '').trim();
			if (!val || !/^[a-zA-Z0-9][a-zA-Z0-9._-]{0,14}$/.test(val))
				return _('Please select a valid network port');
			var dup = false;
			uci.sections('airoha_qos', 'port', function(sec) {
				if (sec['.name'] !== section_id && sec.device === val)
					dup = true;
			});
			if (dup)
				return _('A configuration rule already exists for this port; please edit the existing row');
			return true;
		};

		o = sPort.option(form.ListValue, 'egress_mode', _('Egress 8-VoQ Mode'));
		o.value('none', _('None (No 8-VoQ)'));
		o.value('ets', _('8-VoQ Hybrid (SP + WRR)'));
		o.value('sp', _('8-VoQ Strict Priority'));
		o.default = 'ets';
		o.rmempty = false;
		o.forcewrite = true;
		o.cfgvalue = function(section_id) {
			var v = uci.get('airoha_qos', section_id, 'egress_mode');
			if (v === 'tbf')
				return 'none';
			return v || 'ets';
		};

		o = sPort.option(form.Value, 'strict_bands', _('Strict Top Queues (0..8)'));
		o.datatype = 'range(0,8)'; o.default = '2'; o.rmempty = false; o.forcewrite = true;
		o.depends('egress_mode', 'ets');

		o = sPort.option(form.Value, 'shaper_kbps', _('HW Port Shaper (kbps)'),
			_('0 = Unlimited (default). Coexists with 8-VoQ ETS/SP. Recommended when using an Ethernet port as WAN (set to 90%–95% of contracted speed); keep 0 for direct PON WAN in normal use.'));
		o.datatype = 'range(0,32767999)';
		o.default = '0';
		o.placeholder = '0';
		o.rmempty = false;
		o.forcewrite = true;
		o.cfgvalue = function(section_id) {
			var v = uci.get('airoha_qos', section_id, 'shaper_kbps');
			return (v != null && String(v).trim() !== '') ? String(v) : '0';
		};

		o = sPort.option(form.Value, 'shaper_burst', _('Shaper Burst (Bytes)'),
			_('Token bucket burst buffer (default 65536, min 16384 for TSO/GSO safety). Applied only when HW Port Shaper > 0.'));
		o.datatype = 'range(16384,1048320)';
		o.default = '65536';
		o.placeholder = '65536';
		o.rmempty = false;
		o.modalonly = true;

		o = sPort.option(form.Flag, 'ingress_enable', _('Ingress HW Police'));
		o.default = '0'; o.rmempty = false;
		o = sPort.option(form.Value, 'ingress_cir_kbps', _('Ingress CIR (kbps)'));
		o.datatype = 'range(1,32767999)'; o.depends('ingress_enable', '1'); o.rmempty = false;

		return m.render().then(function(formNode) {
			return qos.setupLivePage(
				_('Port 8-VoQ Shaping & RTT Autorate'),
				_('Configure hardware 8-VoQ ETS/SP schedulers, coexisting hardware port shapers (Ethernet QDMA & PON PUC), ingress policers, and dynamic RTT autorate.'),
				liveMount,
				function(data) { renderLive(data); refreshNpuBadge(); },
				formNode,
				{
					statusScope: 'ports',
					extraControls: [
						function() { return npuBadgeMount; }
					]
				}
			);
		});
	}
});
