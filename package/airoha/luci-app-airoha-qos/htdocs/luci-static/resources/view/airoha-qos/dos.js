// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require view';
'require dom';
'require form';
'require ui';
'require uci';
'require airoha-qos.common as q';

var DOS_RULES = [
	{ id: 'null_scan', label: _('TCP NULL Scan (all TCP flags zero)') },
	{ id: 'xma_scan', label: _('TCP Xmas Scan (FIN+URG+PSH flags set)') },
	{ id: 'syn_fin_scan', label: _('TCP SYN+FIN Scan (illegal combined flags)') },
	{ id: 'blat_attacks', label: _('Blat Attack (source port equals destination port)') },
	{ id: 'icmp_fragment', label: _('ICMP Fragment Attack (fragmented ICMP packets)') },
	{ id: 'syn_flood', label: _('TCP SYN Flood (rate-limited half-open bursts)') },
	{ id: 'fin_flood', label: _('TCP FIN Flood (rate-limited teardown bursts)') },
	{ id: 'icmp_flood', label: _('ICMP Flood (rate-limited ping request bursts)') }
];

var DOS_LABEL_MAP = {};
DOS_RULES.forEach(function(r) { DOS_LABEL_MAP[r.id] = r.label; });

function fmtNum(n) {
	if (n == null || !isFinite(Number(n)))
		return '—';
	return Number(n).toLocaleString();
}

return view.extend({
	load: function() {
		return uci.load('airoha_qos');
	},

	render: function() {
		var liveMount = E('div');
		var lastRefresh = null;
		var canWrite = L.hasViewPermission();

		function renderLiveDos(data) {
			var dos = (data && data.dos) || {};
			var enabled = !!dos.enabled;
			var disabledList = Array.isArray(dos.disabled_types) ? dos.disabled_types : [];
			var disabledSet = {};
			disabledList.forEach(function(id) { disabledSet[id] = true; });

			var byId = {};
			(dos.types || []).forEach(function(t) {
				var key = t.id || t.name;
				if (key) byId[key] = t;
			});

			var activeCount = 0;
			var rows = DOS_RULES.map(function(meta) {
				var live = byId[meta.id] || {};
				var isOn = (live.enabled != null) ? !!live.enabled : (enabled && !disabledSet[meta.id]);
				if (isOn) activeCount++;
				var statusBadge = !enabled
					? q.badge(_('Inactive'), '')
					: (isOn ? q.badge(_('Enabled'), 'good') : q.badge(_('Exempted'), 'warn'));
				var drops = Number(live.drops || 0);
				var bytes = Number(live.bytes || 0);
				return E('tr', {}, [
					E('td', { class: 'aq-mono' }, [meta.id]),
					E('td', {}, [live.label ? _(live.label) : meta.label]),
					E('td', {}, [statusBadge]),
					E('td', { class: 'aq-mono', style: drops > 0 ? 'color:var(--aq-warn);font-weight:600' : '' }, [fmtNum(drops)]),
					E('td', { class: 'aq-mono' }, [q.formatBytes(bytes)])
				]);
			});

			var totalDrops = dos.total_drops != null ? Number(dos.total_drops) : 0;

			var resetBtn = canWrite ? E('button', {
				type: 'button',
				class: 'btn cbi-button aq-btn-sm',
				click: function() {
					resetBtn.disabled = true;
					q.callClearDosFlood({}).then(function(res) {
						resetBtn.disabled = false;
						if (res && res.ok === false) {
							ui.addNotification(null, E('p', {}, [_('Reset failed: %s').format(res.error || _('Unknown error'))]), 'warning');
							return;
						}
						ui.addNotification(null, E('p', {}, [_('Netfilter DoS drop counters reset.')]), 'info');
						if (lastRefresh) lastRefresh();
					}).catch(function(err) {
						resetBtn.disabled = false;
						ui.addNotification(null, E('p', {}, [err && err.message ? err.message : String(err)]), 'error');
					});
				}
			}, [_('Reset Counters')]) : null;

			dom.content(liveMount, [
				q.guideCard(_('How Netfilter DoS & Flood Protection Works'), [
					_('1. All 8 protection rules execute in the nftables chain "inet fw4 airoha_qos_dos" at prerouting, before connection tracking and hardware flow offload.'),
					_('2. Malformed scan and fragment checks drop matching packets immediately; SYN, FIN, and ICMP flood checks enforce configurable packet-rate thresholds.'),
					_('3. If speed tests or local diagnostics trigger false positives, exempt individual rules or raise the flood thresholds below.')
				]),
				E('div', { class: 'aq-grid' }, [
					q.card(
						_('Protection Engine'),
						q.badge(enabled ? _('%d / 8 Active').format(activeCount) : _('Disabled'), enabled ? 'good' : ''),
						[
							E('div', { class: 'aq-kpi' }, [
								enabled ? _('inet fw4 airoha_qos_dos') : _('Not Enabled')
							]),
							E('p', { class: 'aq-note' }, [
								_('Backend: %s · Prerouting before conntrack and flow offload.').format(dos.backend || 'nftables')
							])
						]
					),
					q.card(
						_('Total Dropped Packets'),
						q.badge(totalDrops > 0 ? _('Drops Logged') : _('Clean'), totalDrops > 0 ? 'warn' : 'good'),
						[
							E('div', { class: 'aq-kpi' }, [fmtNum(totalDrops)]),
							E('p', { class: 'aq-note' }, [
								_('Thresholds: ICMP %s · SYN %s · FIN %s (pkt/s)').format(
									fmtNum(dos.icmp_th != null ? dos.icmp_th : 1000),
									fmtNum(dos.syn_th != null ? dos.syn_th : 2000),
									fmtNum(dos.fin_th != null ? dos.fin_th : 2000)
								)
							])
						]
					)
				]),
				q.card(
					_('Live Netfilter DoS Rules (8 Rules)'),
					resetBtn || q.badge(enabled ? _('Monitoring') : _('Inactive'), ''),
					[
						E('div', { class: 'aq-table-wrap' }, [
							E('table', { class: 'aq-table' }, [
								E('thead', {}, [
									E('tr', {}, [
										E('th', {}, [_('Rule ID')]),
										E('th', {}, [_('Protection Check')]),
										E('th', {}, [_('Status')]),
										E('th', {}, [_('Dropped Packets')]),
										E('th', {}, [_('Dropped Bytes')])
									])
								]),
								E('tbody', {}, rows)
							])
						])
					]
				)
			]);
		}

		var m = new form.Map('airoha_qos', null, null);
		var sg = m.section(form.NamedSection, 'global', 'global', _('Netfilter DoS & Flood Protection Settings'));
		sg.anonymous = true;
		sg.addremove = false;

		var o;
		o = sg.option(form.Flag, 'dos_enabled', _('Enable Netfilter DoS & Flood Protection'),
			_('Installs the 8 nftables prerouting rules in "inet fw4 airoha_qos_dos" before connection tracking and hardware flow offload.'));
		o.rmempty = false;
		o.default = '0';

		o = sg.option(form.Value, 'dos_icmp_th', _('ICMP Flood Threshold (1–65535 pkt/s)'),
			_('Maximum allowed ICMP rate before flood packets are dropped (leave blank for default 1000).'));
		o.depends('dos_enabled', '1');
		o.datatype = 'range(1,65535)';
		o.placeholder = '1000';
		o.rmempty = true;

		o = sg.option(form.Value, 'dos_syn_th', _('TCP SYN Flood Threshold (1–65535 pkt/s)'),
			_('Maximum allowed TCP SYN rate before flood packets are dropped (leave blank for default 2000).'));
		o.depends('dos_enabled', '1');
		o.datatype = 'range(1,65535)';
		o.placeholder = '2000';
		o.rmempty = true;

		o = sg.option(form.Value, 'dos_fin_th', _('TCP FIN Flood Threshold (1–65535 pkt/s)'),
			_('Maximum allowed TCP FIN rate before flood packets are dropped (leave blank for default 2000).'));
		o.depends('dos_enabled', '1');
		o.datatype = 'range(1,65535)';
		o.placeholder = '2000';
		o.rmempty = true;

		o = sg.option(form.MultiValue, 'dos_disabled_types', _('Exempted (Disabled) Attack Types'),
			_('All 8 rules are active when DoS protection is enabled. Select any individual rule here to exempt it if false positives occur.'));
		o.depends('dos_enabled', '1');
		o.rmempty = true;
		DOS_RULES.forEach(function(r) {
			o.value(r.id, r.label);
		});

		return m.render().then(function(formNode) {
			return q.setupLivePage(
				_('DoS & Flood Protection (Netfilter)'),
				_('Configure the 8 nftables prerouting rules in inet fw4 airoha_qos_dos executed before connection tracking and hardware offload.'),
				liveMount,
				function(next) { renderLiveDos(next); },
				formNode,
				{
					statusScope: 'dos',
					extraControls: [
						function(refreshFn) {
							lastRefresh = refreshFn;
							return null;
						}
					]
				}
			);
		});
	}
});
