// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require view';
'require dom';
'require form';
'require rpc';
'require ui';
'require uci';
'require airoha-qos.common as q';

var callMirrorCmd = rpc.declare({
	object: 'luci.airoha-qos',
	method: 'mirror_cmd',
	params: [ 'cmd' ],
	expect: { '': {} },
	reject: true
});

var LAN_PORTS = [ 'lan1', 'lan2', 'lan3', 'lan4' ];

return view.extend({
	load: function() {
		return uci.load('airoha_qos');
	},

	render: function() {
		var liveMount = E('div');
		var lastRefresh = null;
		var canWrite = L.hasViewPermission();

		function renderLiveMirror(data) {
			var mirror = (data && data.mirror) || {};
			var enabled = !!mirror.enabled;
			var monitorPort = mirror.monitor_port || null;
			var sources = Array.isArray(mirror.sources) ? mirror.sources : [];

			var clearBtn = canWrite ? E('button', {
				type: 'button',
				class: 'btn cbi-button cbi-button-remove aq-btn-sm',
				click: function() {
					clearBtn.disabled = true;
					callMirrorCmd('clear').then(function(res) {
						clearBtn.disabled = false;
						if (res && res.ok === false) {
							ui.addNotification(null, E('p', {}, [_('Clear failed: %s').format(res.error || _('Unknown error'))]), 'warning');
							return;
						}
						ui.addNotification(null, E('p', {}, [_('Cleared MT7530 hardware mirror rules.')]), 'info');
						if (lastRefresh) lastRefresh();
					}).catch(function(err) {
						clearBtn.disabled = false;
						ui.addNotification(null, E('p', {}, [err && err.message ? err.message : String(err)]), 'error');
					});
				}
			}, [_('Clear Mirror Rules')]) : null;

			var rows = sources.map(function(s) {
				var dirs = [];
				if (s.ingress) dirs.push(q.badge(_('Ingress (RX)'), 'info'));
				if (s.egress) dirs.push(q.badge(_('Egress (TX)'), 'info'));
				if (!dirs.length) dirs.push(q.badge(_('None'), ''));

				return E('tr', {}, [
					E('td', { class: 'aq-mono' }, [E('strong', {}, [s.dev || '—'])]),
					E('td', {}, [E('div', { style: 'display:flex;flex-wrap:wrap;gap:6px' }, dirs)]),
					E('td', { class: 'aq-mono' }, [s.target || monitorPort || '—']),
					E('td', {}, [s.in_hw ? q.badge(_('HW Offload (MT7530)'), 'good') : q.badge(_('SW Path'), 'warn')])
				]);
			});
			if (!rows.length) {
				rows.push(E('tr', {}, [
					E('td', { colspan: 4, class: 'aq-note' }, [_('No active MT7530 tc mirred rules installed.')])
				]));
			}

			dom.content(liveMount, [
				q.guideCard(_('How MT7530 Switch Hardware Port Mirroring Works'), [
					_('1. Mirrors traffic from selected switch ports (lan1–lan4) to a single target monitor port using MT7530 hardware-offloaded tc mirred rules (in_hw).'),
					_('2. MT7530 hardware supports one monitor port at a time. The selected target port is automatically excluded from source ports to prevent loopback storms.'),
					_('3. Disable mirroring or click "Clear Mirror Rules" after packet capture to avoid consuming monitor port bandwidth.')
				]),
				E('div', { class: 'aq-grid' }, [
					q.card(
						_('Mirror Session Status'),
						q.badge(enabled ? _('Mirroring Active') : _('Disabled'), enabled ? 'warn' : 'good'),
						[
							E('div', { class: 'aq-kpi' }, [
								enabled ? _('%d source port(s)').format(sources.length) : _('Inactive')
							]),
							E('p', { class: 'aq-note' }, [
								_('Backend: %s').format(mirror.backend || 'mt7530_tc_mirred')
							])
						]
					),
					q.card(
						_('Target Monitor Port'),
						q.badge(monitorPort ? _('Assigned') : _('None'), monitorPort ? 'info' : ''),
						[
							E('div', { class: 'aq-kpi aq-mono' }, [monitorPort || '—']),
							E('p', { class: 'aq-note' }, [
								_('Connect your capture host running Wireshark or tcpdump to this switch port.')
							])
						]
					)
				]),
				q.card(
					_('Active Hardware Mirror Rules'),
					clearBtn || q.badge(enabled ? _('Active') : _('Idle'), ''),
					[
						E('div', { class: 'aq-table-wrap' }, [
							E('table', { class: 'aq-table' }, [
								E('thead', {}, [
									E('tr', {}, [
										E('th', {}, [_('Source Port')]),
										E('th', {}, [_('Direction')]),
										E('th', {}, [_('Target Port')]),
										E('th', {}, [_('Offload')])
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
		var sg = m.section(form.NamedSection, 'global', 'global', _('MT7530 Hardware Port Mirroring Settings'));
		sg.anonymous = true;
		sg.addremove = false;

		var o;
		o = sg.option(form.Flag, 'mirror_enabled', _('Enable MT7530 Hardware Port Mirroring'),
			_('Installs hardware-offloaded tc mirred rules on the MT7530 switch to copy selected LAN port frames to the target monitor port.'));
		o.default = '0';
		o.rmempty = false;

		o = sg.option(form.MultiValue, 'mirror_src', _('Source Ports to Mirror'),
			_('Select one or more LAN switch ports to mirror. The target monitor port is automatically excluded from sources.'));
		o.depends('mirror_enabled', '1');
		o.rmempty = true;
		LAN_PORTS.forEach(function(p) {
			o.value(p, p.toUpperCase());
		});

		o = sg.option(form.ListValue, 'mirror_dir', _('Mirror Direction'));
		o.depends('mirror_enabled', '1');
		o.default = 'both';
		o.value('both', _('Ingress + Egress (RX + TX)'));
		o.value('ingress', _('Ingress (RX) only'));
		o.value('egress', _('Egress (TX) only'));

		o = sg.option(form.ListValue, 'mirror_port', _('Target Monitor Port'),
			_('MT7530 supports one monitor port. Packets copied from source ports are transmitted out of this port and it is automatically excluded from sources.'));
		o.depends('mirror_enabled', '1');
		o.default = 'lan4';
		LAN_PORTS.forEach(function(p) {
			o.value(p, p.toUpperCase());
		});

		return m.render().then(function(formNode) {
			return q.setupLivePage(
				_('MT7530 Switch Hardware Port Mirroring'),
				_('Mirror selected MT7530 LAN switch ports (lan1–lan4) to a dedicated monitor port via hardware-offloaded tc mirred rules.'),
				liveMount,
				function(next) { renderLiveMirror(next); },
				formNode,
				{
					statusScope: 'mirror',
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
