// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require baseclass';
'require dom';
'require rpc';
'require ui';
'require airoha-qos.common as qos';

var params = ['enabled', 'server', 'port', 'hostname', 'format', 'facility', 'severity',
	'interval_ms', 'source', 'include_mac', 'include_device_name', 'include_src_ip',
	'include_dst_ip', 'include_domain', 'include_category'];

function declare(method, args) {
	return rpc.declare({
		object: 'luci.airoha-qos', method: method, params: args || [],
		expect: { '': {} }, reject: true
	});
}

var read = declare('syslog_status');
var save = declare('syslog_save_config', params);
var test = declare('syslog_test');
var reset = declare('syslog_reset_stats');

function create() {
	var badge = E('span'), status = E('div'), settings = E('div');
	var node = qos.card(_('Remote audit logs · Syslog'), badge, [status, settings]);
	var writable = L.hasViewPermission(), draft, current, dirty = false, busy = false;
	var sample = null, ready = false, pending = false, revision = 0, testBtn, resetBtn, saveBtn, form;

	function buttons() {
		if (!writable || !form) return;
		form.disabled = busy;
		saveBtn.disabled = busy || (draft.enabled && !ready);
		testBtn.disabled = busy || dirty || !ready || !current.config.enabled;
		resetBtn.disabled = busy || !current.running;
	}

	function changed() {
		dirty = true;
		buttons();
	}

	function action(kind) {
		if (busy || !writable) return;
		if (kind === 'save' && draft.enabled) {
			if (!draft.server.trim() || !Number.isInteger(draft.port) || draft.port < 1 || draft.port > 65535 || !draft.source.length) {
				ui.addNotification(null, E('p', {}, [_('Enter a server IP, valid UDP port and at least one event type.')]), 'error');
				return;
			}
		}
		busy = true;
		revision++;
		buttons();
		var req = kind === 'save' ? save.apply(null, params.map(function(k) { return draft[k]; })) :
			(kind === 'test' ? test() : reset());
		req.then(function(result) {
			if (!result || !result.ok) {
				var reason = result && result.error ? _(result.error) : _('Syslog operation failed. Check the system log.');
				if (result && result.detail) reason += ' ' + result.detail;
				throw new Error(reason);
			}
			if (kind === 'save') {
				dirty = false;
				current.config = result.config;
				renderForm(result.config);
			}
			var message = kind === 'save' ? _('Syslog settings saved.') :
				kind === 'test' ? _('Test datagram sent locally. Confirm receipt on the Syslog server.') :
					_('Counter reset requested.');
			ui.addNotification(null, E('p', {}, [result.warning ? _(result.warning) : message]),
				result.warning ? 'warning' : 'info');
		}).catch(function(err) {
			ui.addNotification(null, E('p', {}, [err.message || String(err)]), 'error');
		}).finally(function() {
			busy = false;
			buttons();
			refresh();
		});
	}

	function check(label, checked, onChange) {
		return E('label', { class: 'aq-syslog-check' }, [
			E('input', { type: 'checkbox', checked: checked ? 'checked' : null,
				change: function(ev) { onChange(ev.target.checked); changed(); } }), label
		]);
	}

	function toggle(key, label) {
		return check(label, draft[key], function(value) { draft[key] = value; });
	}

	function field(key, label, values, placeholder) {
		var attrs = { class: 'aq-sel', name: 'syslog_' + key };
		var control;
		if (values) {
			attrs.change = function(ev) {
				draft[key] = key === 'interval_ms' ? Number(ev.target.value) : ev.target.value;
				changed();
			};
			control = E('select', attrs, values.map(function(pair) {
				var v = Array.isArray(pair) ? pair[0] : pair;
				return E('option', { value: String(v), selected: v === draft[key] ? 'selected' : null },
					[Array.isArray(pair) ? pair[1] : v.toUpperCase()]);
			}));
		} else {
			attrs.type = key === 'port' ? 'number' : 'text';
			attrs.placeholder = placeholder || '';
			attrs.value = String(draft[key] || '');
			if (key === 'port') { attrs.min = '1'; attrs.max = '65535'; }
			else attrs.maxlength = key === 'hostname' ? '63' : '45';
			attrs.input = function(ev) {
				draft[key] = key === 'port' ? Number(ev.target.value) : ev.target.value;
				changed();
			};
			control = E('input', attrs);
		}
		return E('label', { class: 'aq-syslog-field' }, [label, control]);
	}

	function button(label, kind) {
		return E('button', { type: 'button', class: 'btn cbi-button aq-btn-sm' + (kind === 'save' ? ' cbi-button-apply' : ''),
			click: function() { action(kind); } }, [label]);
	}

	function renderForm(cfg) {
		draft = Object.assign({}, cfg, { source: cfg.source.slice() });
		form = E('fieldset', { class: 'aq-syslog-form', disabled: writable ? null : 'disabled' }, [
			toggle('enabled', _('Forward new audit events over UDP')),
			E('p', { class: 'aq-note' }, [_('Use a trusted network. UDP is unencrypted and delivery is not confirmed. Changes apply only to this exporter.')]),
			E('div', { class: 'aq-audit-cfg-grid' }, [
				field('server', _('Server IPv4 or IPv6 address'), null, '192.168.1.10'),
				field('port', _('UDP port')),
				field('hostname', _('Router identifier'), null, _('System hostname')),
				field('format', _('Message format'), [['rfc5424_json', 'RFC 5424 + JSON'], ['rfc3164', _('RFC 3164 · Text')]]),
				field('facility', _('Facility'), ['local0','local1','local2','local3','local4','local5','local6','local7']),
				field('severity', _('Severity'), ['emerg','alert','crit','err','warning','notice','info','debug']),
				field('interval_ms', _('Read interval'), [[500, '0.5 s'], [1000, '1 s'], [3000, '3 s'], [5000, '5 s']])
			]),
			E('strong', {}, [_('Event types')]),
			E('div', { class: 'aq-syslog-grid' }, current.sources.map(function(src) {
				return check(qos.sourceLabel(src), draft.source.indexOf(src) >= 0, function(on) {
					draft.source = draft.source.filter(function(s) { return s !== src; });
					if (on) draft.source.push(src);
				});
			})),
			E('p', { class: 'aq-note' }, [_('DNS events also require DNS auditing above. Only events present in the DPI ring are exported.')]),
			E('strong', {}, [_('Optional fields')]),
			E('div', { class: 'aq-syslog-grid' }, [
				toggle('include_src_ip', _('Source IP')), toggle('include_dst_ip', _('Destination IP')),
				toggle('include_mac', _('Device MAC')), toggle('include_device_name', _('Device name')),
				toggle('include_domain', _('Full domain')), toggle('include_category', _('Fixed group category'))
			]),
			E('p', { class: 'aq-note' }, [_('Application names, IDs, ports and event metadata are included. Enable identifying fields only when needed.')])
		]);
		var children = [form];
		if (writable) {
			saveBtn = button(_('Save Syslog settings'), 'save');
			testBtn = button(_('Send test log'), 'test');
			resetBtn = button(_('Reset export counters'), 'reset');
			children.push(E('div', { class: 'aq-actions-row' }, [saveBtn, testBtn, resetBtn]));
		}
		dom.content(settings, children);
	}

	function update(st) {
		var replaceForm = !draft || (!dirty && JSON.stringify(current.config) !== JSON.stringify(st.config));
		current = st;
		if (replaceForm) renderForm(st.config);
		var stats = st.stats || {};
		var label = !st.config.enabled ? _('Disabled') : !ready ? _('Audit unavailable') :
			st.running ? _('Running') : _('Stopped');
		dom.content(badge, [qos.badge(label, st.running && ready ? 'good' : 'info')]);
		var parts = [];
		if (st.error || !ready)
			parts.push(E('p', { class: 'aq-note' }, [st.error ? _(st.error) : _('Enable behavior audit and load the DPI module first.')]));
		if (st.config.enabled) {
			var now = Date.now(), rate = '—';
			if (st.running && sample && sample.server === st.config.server && sample.port === st.config.port &&
			    now > sample.at && stats.sent >= sample.sent)
				rate = ((stats.sent - sample.sent) * 1000 / (now - sample.at)).toFixed(1);
			sample = st.running ? { server: st.config.server, port: st.config.port, sent: stats.sent, at: now } : null;
			var metrics = [[_('Sent locally'), stats.sent], [_('Events per second'), rate], [_('Send errors'), stats.failed],
				[_('Queued'), st.pending], [_('Queued bytes'), st.pending_bytes], [_('Dropped'), stats.dropped], [_('Sequence gaps'), stats.missed],
				[_('Filtered'), stats.filtered], [_('Malformed'), stats.malformed], [_('Read errors'), stats.read_errors],
				[_('Last sequence'), st.last_seq], [_('Last local send'), stats.last_send ? new Date(stats.last_send * 1000).toLocaleString() : '—']];
			parts.push(E('div', { class: 'aq-syslog-grid aq-storage-box' }, metrics.map(function(m) {
				return E('div', {}, [E('span', { class: 'aq-note' }, [m[0]]), E('strong', {}, [m[1] == null ? '—' : String(m[1])])]);
			})));
			if (stats.error)
				parts.push(E('p', { class: 'aq-note' }, [stats.error === 'read' ? _('Cannot read the audit ring. Retrying.') : _('Local UDP send failed. Retrying with backoff.')]));
		} else sample = null;
		dom.content(status, parts);
		buttons();
	}

	function refresh(audit) {
		if (audit) ready = !!(audit.dpi && audit.dpi.available && audit.config && audit.config.enabled);
		if (pending || busy) return;
		pending = true;
		var id = revision;
		return read().then(function(st) {
			if (id === revision) update(st);
		}).catch(function() {
			dom.content(badge, [qos.badge(_('Cannot read Syslog status'), 'warn')]);
		}).finally(function() { pending = false; });
	}

	return { node: node, refresh: refresh };
}

return baseclass.extend({ create: create });
