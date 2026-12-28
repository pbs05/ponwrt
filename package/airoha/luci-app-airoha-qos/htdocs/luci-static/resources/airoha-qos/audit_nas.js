// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require baseclass';
'require dom';
'require rpc';
'require ui';
'require airoha-qos.common as qos';

var saveParams = [
	'enabled', 'ram_max_entries', 'url', 'username', 'password', 'clear_password',
	'insecure_tls', 'schedule_mode', 'daily_time', 'interval_hours',
	'watermark_flush', 'watermark_pct', 'format', 'subdir_layout', 'retain_days',
	'hostname', 'source', 'include_mac', 'include_device_name', 'include_domain',
	'include_src_ip', 'include_dst_ip', 'include_category'
];

function decl(method, args) {
	return rpc.declare({
		object: 'luci.airoha-qos',
		method: method,
		params: args || [],
		expect: { '': {} },
		reject: true
	});
}

var callStatus = decl('nas_status');
var callSave = decl('nas_save_config', saveParams);
var callTest = decl('nas_test');
var callFlush = decl('nas_flush_now');
var callReset = decl('nas_reset_stats');

function estimateRamBytes(entries) {
	var n = Math.max(4096, Number(entries) || 4096);
	var hot = Math.min(4096, n);
	var cold = Math.max(0, n - 4096);
	return hot * 320 + cold * 48;
}

function fmtShortEntries(n) {
	var v = Number(n) || 0;
	if (v >= 1024 && v % 1024 === 0)
		return (v / 1024) + 'K';
	return String(v);
}

function fmtClock(ts) {
	if (!ts || !isFinite(Number(ts)) || Number(ts) <= 0)
		return '—';
	var d = new Date(Number(ts) * 1000);
	return d.toLocaleString();
}

function create() {
	var badge = E('span');
	var statusEl = E('div');
	var formEl = E('div');
	var node = qos.card(_('RAM Buffer & Scheduled NAS Archival (WebDAV)'), badge, [statusEl, formEl]);

	var writable = L.hasViewPermission();
	var current = null;
	var draft = null;
	var dirty = false;
	var busy = false;
	var ready = false;
	var pending = false;
	var revision = 0;

	var fieldSet = null;
	var saveBtn = null;
	var testBtn = null;
	var flushBtn = null;
	var resetBtn = null;
	var estNoteEl = null;

	function updateEstNote() {
		if (!estNoteEl || !draft) return;
		var n = Math.max(4096, Math.min(524288, parseInt(draft.ram_max_entries, 10) || 4096));
		var est = estimateRamBytes(n);
		var mem = (current && current.memory) || {};
		var warn = (mem.safe_max_entries && n > mem.safe_max_entries)
			? (' · ' + _('Exceeds recommended %d').format(mem.safe_max_entries))
			: '';
		dom.content(estNoteEl, [
			_('Estimated tmpfs footprint: ≈ %s (%d entries · gzipped cold segments, zero flash wear)').format(qos.formatBytes(est), n) + warn
		]);
		estNoteEl.style.color = warn ? 'var(--aq-warn)' : '';
	}

	function syncButtons() {
		if (!writable || !fieldSet) return;
		fieldSet.disabled = busy;
		if (saveBtn) saveBtn.disabled = busy || !ready;
		if (testBtn) testBtn.disabled = busy || dirty || !current || !current.config || !current.config.url || !current.curl_available;
		if (flushBtn) flushBtn.disabled = busy || dirty || !ready || !current || !current.config || !current.config.enabled || !current.curl_available;
		if (resetBtn) resetBtn.disabled = busy || !current || !current.running;
	}

	function markDirty() {
		dirty = true;
		syncButtons();
	}

	function runAction(kind) {
		if (busy || !writable || !draft) return;
		if (kind === 'save') {
			var n = parseInt(draft.ram_max_entries, 10);
			if (!isFinite(n) || n < 4096 || n > 524288) {
				ui.addNotification(null, E('p', {}, [_('RAM buffer size must be between 4096 and 524288 entries.')]), 'error');
				return;
			}
			if (draft.enabled && !String(draft.url || '').trim()) {
				ui.addNotification(null, E('p', {}, [_('Enter a valid WebDAV HTTP/HTTPS URL before enabling NAS archival.')]), 'error');
				return;
			}
			if (!draft.source || !draft.source.length) {
				ui.addNotification(null, E('p', {}, [_('Select at least one event type.')]), 'error');
				return;
			}
		}
		busy = true;
		revision++;
		syncButtons();

		var req;
		if (kind === 'save') {
			req = callSave.apply(null, saveParams.map(function(k) { return draft[k]; }));
		} else if (kind === 'test') {
			req = callTest();
		} else if (kind === 'flush') {
			req = callFlush();
		} else {
			req = callReset();
		}

		req.then(function(res) {
			if (!res || !res.ok) {
				var msg = (res && res.error) ? _(res.error) : _('NAS archive operation failed.');
				throw new Error(msg);
			}
			if (kind === 'save') {
				dirty = false;
				current.config = res.config;
				renderForm(res.config);
				ui.addNotification(null, E('p', {}, [res.warning ? _(res.warning) : _('RAM buffer & NAS archival settings saved and applied.')]), res.warning ? 'warning' : 'info');
			} else if (kind === 'test') {
				ui.addNotification(null, E('p', {}, [_('WebDAV NAS connection & write test succeeded (HTTP %d).').format(res.http_code || 201)]), 'info');
			} else if (kind === 'flush') {
				if (res.empty) {
					ui.addNotification(null, E('p', {}, [_('RAM buffer is currently empty — no new audit events to archive (NAS was not woken).')]), 'info');
				} else {
					var extra = res.pruned > 0 ? (' · ' + _('pruned %d expired').format(res.pruned)) : '';
					ui.addNotification(null, E('p', {}, [
						_('Archived %d events (%s) to NAS: %s').format(res.events || 0, qos.formatBytes(res.bytes || 0), res.remote_file || '') + extra
					]), 'info');
				}
			} else {
				ui.addNotification(null, E('p', {}, [_('NAS archiver counters reset requested.')]), 'info');
			}
		}).catch(function(err) {
			ui.addNotification(null, E('p', {}, [err && err.message ? err.message : String(err)]), 'error');
		}).finally(function() {
			busy = false;
			syncButtons();
			refresh();
		});
	}

	function check(label, checked, onChange) {
		return E('label', { class: 'aq-syslog-check' }, [
			E('input', {
				type: 'checkbox',
				checked: checked ? 'checked' : null,
				change: function(ev) { onChange(!!ev.target.checked); markDirty(); }
			}),
			label
		]);
	}

	function renderForm(cfg) {
		var mem = (current && current.memory) || { presets: [{ entries: 4096 }, { entries: 32768 }, { entries: 65536 }], recommended_entries: 32768, safe_max_entries: 131072 };
		draft = Object.assign({}, cfg, {
			password: '',
			clear_password: false,
			source: Array.isArray(cfg.source) ? cfg.source.slice() : []
		});

		var ramInp = E('input', {
			type: 'number',
			class: 'aq-sel',
			min: '4096',
			max: '524288',
			step: '4096',
			value: String(draft.ram_max_entries || 32768),
			input: function(ev) {
				draft.ram_max_entries = parseInt(ev.target.value, 10) || 4096;
				markDirty();
				updateEstNote();
				syncPresetChips();
			}
		});

		var presetBtns = [];
		function syncPresetChips() {
			var curN = parseInt(draft.ram_max_entries, 10) || 4096;
			presetBtns.forEach(function(pair) {
				pair.el.className = 'aq-nas-preset' + (pair.entries === curN ? ' is-active' : '');
			});
		}

		var presetWrap = E('div', { class: 'aq-nas-presets' }, (mem.presets || []).map(function(p) {
			var isRec = (p.entries === mem.recommended_entries);
			var btn = E('button', {
				type: 'button',
				class: 'aq-nas-preset' + (p.entries === draft.ram_max_entries ? ' is-active' : ''),
				click: function() {
					draft.ram_max_entries = p.entries;
					ramInp.value = String(p.entries);
					markDirty();
					updateEstNote();
					syncPresetChips();
				}
			}, [
				E('span', { style: 'display:inline-flex;align-items:center;gap:4px' }, [fmtShortEntries(p.entries), isRec ? qos.icon('star', 11) : null]),
				E('span', { class: 'aq-nas-preset-sub' }, ['≈' + qos.formatBytes(p.est_bytes || estimateRamBytes(p.entries))])
			]);
			presetBtns.push({ entries: p.entries, el: btn });
			return btn;
		}));

		estNoteEl = E('p', { class: 'aq-note', style: 'margin:6px 0 0' });
		updateEstNote();

		var dailyField, ivField;
		function updateSchedVis() {
			if (dailyField) dailyField.style.display = draft.schedule_mode === 'daily' ? '' : 'none';
			if (ivField) ivField.style.display = draft.schedule_mode === 'interval' ? '' : 'none';
		}

		var schedSel = E('select', {
			class: 'aq-sel',
			change: function(ev) {
				draft.schedule_mode = ev.target.value;
				markDirty();
				updateSchedVis();
			}
		}, [
			E('option', { value: 'daily', selected: draft.schedule_mode === 'daily' ? 'selected' : null }, [_('Daily at fixed time (Best for HDD sleep)')]),
			E('option', { value: 'interval', selected: draft.schedule_mode === 'interval' ? 'selected' : null }, [_('Periodic interval (Every N hours)')])
		]);

		dailyField = E('label', { class: 'aq-syslog-field' }, [
			_('Daily archive time (HH:MM)'),
			E('input', {
				type: 'time',
				class: 'aq-sel',
				value: draft.daily_time || '03:30',
				change: function(ev) { draft.daily_time = ev.target.value || '03:30'; markDirty(); }
			})
		]);

		ivField = E('label', { class: 'aq-syslog-field' }, [
			_('Archive interval'),
			E('select', {
				class: 'aq-sel',
				change: function(ev) { draft.interval_hours = Number(ev.target.value) || 12; markDirty(); }
			}, (current.intervals || [1, 3, 6, 12, 24]).map(function(h) {
				return E('option', { value: String(h), selected: Number(draft.interval_hours) === h ? 'selected' : null }, [_('Every %d hour(s)').format(h)]);
			}))
		]);
		updateSchedVis();

		var wmPctSel = E('select', {
			class: 'aq-sel',
			style: 'width:auto;min-width:86px',
			change: function(ev) { draft.watermark_pct = Number(ev.target.value) || 85; markDirty(); }
		}, [75, 80, 85, 90, 95].map(function(p) {
			return E('option', { value: String(p), selected: Number(draft.watermark_pct) === p ? 'selected' : null }, [p + '%']);
		}));

		var fmtLabels = {
			jsonl_gz: _('JSONL + Gzip (.jsonl.gz · Recommended)'),
			csv_gz: _('CSV + Gzip (.csv.gz · Excel)'),
			jsonl: _('Plain JSONL (.jsonl)'),
			csv: _('Plain CSV (.csv)')
		};
		var layoutLabels = {
			monthly: _('Monthly folders (YYYY-MM/)'),
			daily: _('Daily folders (YYYY-MM-DD/)'),
			flat: _('Flat (single folder)')
		};

		var passInp = E('input', {
			type: 'password',
			class: 'aq-sel',
			autocomplete: 'new-password',
			placeholder: cfg.has_password ? _('(Saved — leave blank to keep)') : _('Optional WebDAV password'),
			value: '',
			input: function(ev) {
				draft.password = ev.target.value;
				if (draft.password) draft.clear_password = false;
				markDirty();
			}
		});

		fieldSet = E('fieldset', { class: 'aq-syslog-form', disabled: writable ? null : 'disabled' }, [
			/* Section 1: Memory-adaptive RAM buffer sizing */
			E('div', { class: 'aq-storage-box', style: 'margin-bottom:14px' }, [
				E('div', { style: 'display:flex;flex-wrap:wrap;justify-content:space-between;align-items:center;gap:8px;margin-bottom:8px' }, [
					E('strong', { style: 'font-size:13px' }, [_('1. Memory-Adaptive RAM Buffer Capacity')]),
					E('span', { class: 'aq-mono aq-note', style: 'margin:0' }, [
						_('RAM: %d MiB total · %d MiB available · Safe max %d').format(
							mem.total_mb || 0, mem.avail_mb || 0, mem.safe_max_entries || 4096
						)
					])
				]),
				presetWrap,
				E('div', { style: 'display:flex;flex-wrap:wrap;align-items:center;gap:10px;margin-top:8px' }, [
					E('label', { style: 'display:inline-flex;align-items:center;gap:8px;margin:0;font-size:12.5px' }, [
						_('Custom max entries:'),
						E('span', { style: 'width:128px;display:inline-block' }, [ramInp])
					])
				]),
				estNoteEl
			]),

			/* Section 2: Scheduled WebDAV NAS Archival */
			E('strong', { style: 'font-size:13px;display:block;margin-bottom:6px' }, [_('2. Scheduled WebDAV NAS Archival (Disk-Sleep Friendly)')]),
			check(_('Enable scheduled batch archive upload to NAS via WebDAV'), draft.enabled, function(v) { draft.enabled = v; }),
			E('p', { class: 'aq-note' }, [
				_('Buffers events silently in compressed RAM tmpfs and uploads ONE consolidated archive per schedule window — avoiding continuous NAS disk wakeups to save power and HDD lifespan.')
			]),

			E('div', { class: 'aq-audit-cfg-grid' }, [
				E('label', { class: 'aq-syslog-field' }, [
					_('WebDAV Base URL'),
					E('input', {
						type: 'text',
						class: 'aq-sel',
						placeholder: 'http://192.168.2.104:5005/audit',
						value: draft.url || '',
						input: function(ev) { draft.url = ev.target.value; markDirty(); }
					})
				]),
				E('label', { class: 'aq-syslog-field' }, [
					_('WebDAV Username'),
					E('input', {
						type: 'text',
						class: 'aq-sel',
						autocomplete: 'username',
						placeholder: _('Optional'),
						value: draft.username || '',
						input: function(ev) { draft.username = ev.target.value; markDirty(); }
					})
				]),
				E('label', { class: 'aq-syslog-field' }, [
					_('WebDAV Password'),
					passInp
				]),
				E('label', { class: 'aq-syslog-field' }, [
					_('Schedule Mode'),
					schedSel
				]),
				dailyField,
				ivField,
				E('label', { class: 'aq-syslog-field' }, [
					_('Archive Format'),
					E('select', {
						class: 'aq-sel',
						change: function(ev) { draft.format = ev.target.value; markDirty(); }
					}, (current.formats || ['jsonl_gz', 'csv_gz', 'jsonl', 'csv']).map(function(f) {
						return E('option', { value: f, selected: draft.format === f ? 'selected' : null }, [fmtLabels[f] || f]);
					}))
				]),
				E('label', { class: 'aq-syslog-field' }, [
					_('NAS Archive Directory Layout'),
					E('select', {
						class: 'aq-sel',
						change: function(ev) { draft.subdir_layout = ev.target.value; markDirty(); }
					}, (current.layouts || ['monthly', 'daily', 'flat']).map(function(l) {
						return E('option', { value: l, selected: draft.subdir_layout === l ? 'selected' : null }, [layoutLabels[l] || l]);
					}))
				]),
				E('label', { class: 'aq-syslog-field' }, [
					_('Auto-Prune on NAS (days, 0 = forever)'),
					E('input', {
						type: 'number',
						class: 'aq-sel',
						min: '0',
						max: '3650',
						value: String(draft.retain_days != null ? draft.retain_days : 90),
						input: function(ev) { draft.retain_days = parseInt(ev.target.value, 10) || 0; markDirty(); }
					})
				]),
				E('label', { class: 'aq-syslog-field' }, [
					_('Router Identifier (Filename Prefix)'),
					E('input', {
						type: 'text',
						class: 'aq-sel',
						maxlength: '63',
						placeholder: _('System hostname'),
						value: draft.hostname || '',
						input: function(ev) { draft.hostname = ev.target.value; markDirty(); }
					})
				])
			]),

			E('div', { style: 'display:flex;flex-wrap:wrap;gap:12px 20px;align-items:center;margin:10px 0 6px' }, [
				E('div', { style: 'display:inline-flex;align-items:center;gap:8px;flex-wrap:wrap' }, [
					check(_('Early flush when RAM buffer reaches'), draft.watermark_flush, function(v) { draft.watermark_flush = v; }),
					wmPctSel
				]),
				check(_('Ignore self-signed HTTPS TLS certificate'), draft.insecure_tls, function(v) { draft.insecure_tls = v; }),
				cfg.has_password ? check(_('Clear saved password'), false, function(v) {
					draft.clear_password = v;
					if (v) { draft.password = ''; passInp.value = ''; }
				}) : null
			]),
			E('p', { class: 'aq-note', style: 'margin:0 0 12px' }, [
				_('Uncheck early flush if you strictly never want bursts to wake NAS disks ahead of schedule (oldest buffered records roll over in RAM). Retention pruning runs automatically inside the same upload window.')
			]),

			/* Section 3: Collapsible event filter & privacy controls */
			E('details', { class: 'aq-nas-details' }, [
				E('summary', {}, [_('Event Categories & Privacy Fields (Optional Filter)')]),
				E('div', { style: 'padding-top:10px' }, [
					E('strong', { style: 'font-size:12.5px' }, [_('Event types')]),
					E('div', { class: 'aq-syslog-grid' }, (current.sources || []).map(function(src) {
						return check(qos.sourceLabel(src), draft.source.indexOf(src) >= 0, function(on) {
							draft.source = draft.source.filter(function(s) { return s !== src; });
							if (on) draft.source.push(src);
						});
					})),
					E('strong', { style: 'font-size:12.5px' }, [_('Archived fields')]),
					E('div', { class: 'aq-syslog-grid' }, [
						check(_('Source IP'), draft.include_src_ip, function(v) { draft.include_src_ip = v; }),
						check(_('Destination IP'), draft.include_dst_ip, function(v) { draft.include_dst_ip = v; }),
						check(_('Device MAC'), draft.include_mac, function(v) { draft.include_mac = v; }),
						check(_('Device name'), draft.include_device_name, function(v) { draft.include_device_name = v; }),
						check(_('Full domain'), draft.include_domain, function(v) { draft.include_domain = v; }),
						check(_('Fixed group category'), draft.include_category, function(v) { draft.include_category = v; })
					])
				])
			])
		]);

		var kids = [fieldSet];
		if (writable) {
			saveBtn = E('button', { type: 'button', class: 'btn cbi-button cbi-button-apply aq-btn-sm', click: function() { runAction('save'); } }, [_('Save & Apply NAS / RAM Settings')]);
			testBtn = E('button', { type: 'button', class: 'btn cbi-button aq-btn-sm', click: function() { runAction('test'); } }, [_('Test NAS Connection')]);
			flushBtn = E('button', { type: 'button', class: 'btn cbi-button aq-btn-sm', click: function() { runAction('flush'); } }, [_('Archive to NAS Now')]);
			resetBtn = E('button', { type: 'button', class: 'btn cbi-button aq-btn-sm', click: function() { runAction('reset'); } }, [_('Reset Archiver Counters')]);
			kids.push(E('div', { class: 'aq-actions-row' }, [saveBtn, testBtn, flushBtn, resetBtn]));
		}
		dom.content(formEl, kids);
		syncButtons();
	}

	function renderStatus(st) {
		var cfg = st.config || {};
		var stats = st.stats || {};
		var cap = Number(cfg.ram_max_entries || 4096);
		var buf = Number(st.buffered_events || 0);
		var bufBytes = Number(st.buffered_bytes || 0);

		var bLabel, bTone;
		if (!ready) {
			bLabel = _('Audit unavailable');
			bTone = 'warn';
		} else if (cfg.enabled) {
			if (stats.last_error) {
				bLabel = _('Upload Warning');
				bTone = 'warn';
			} else if (st.running) {
				bLabel = _('NAS Scheduled Active');
				bTone = 'good';
			} else {
				bLabel = _('Stopped');
				bTone = 'warn';
			}
		} else if (cap > 4096) {
			bLabel = st.running ? _('Extended RAM Buffer (%s)').format(fmtShortEntries(cap)) : _('RAM Buffer Ready');
			bTone = 'info';
		} else {
			bLabel = _('Default 4K Ring');
			bTone = '';
		}
		dom.content(badge, [qos.badge(bLabel, bTone)]);

		var parts = [];
		if (st.error)
			parts.push(E('p', { class: 'aq-note', style: 'color:var(--aq-danger)' }, [_(st.error)]));
		if (cfg.enabled && !st.curl_available)
			parts.push(E('p', { class: 'aq-note', style: 'color:var(--aq-warn)' }, [_('curl binary is not installed; install curl to enable WebDAV NAS uploads.')]));
		if (stats.last_error)
			parts.push(E('p', { class: 'aq-note', style: 'color:var(--aq-warn);font-weight:600' }, [_('Last NAS upload error: %s').format(stats.last_error)]));

		if (cfg.enabled || cap > 4096 || buf > 0) {
			var pct = cap > 0 ? Math.min(100, Math.round((buf * 100) / cap)) : 0;
			var metrics = [
				[_('RAM Buffered'), buf + ' / ' + cap + ' (' + pct + '%)'],
				[_('RAM Spool Used'), qos.formatBytes(bufBytes) + (st.segment_count ? (' · ' + st.segment_count + ' gz') : '')],
				[_('Next NAS Archive'), cfg.enabled ? fmtClock(st.next_flush_ts) : _('RAM Buffer Only')],
				[_('Archived Files'), stats.uploaded_files != null ? String(stats.uploaded_files) : '0'],
				[_('Archived Events'), stats.uploaded_events != null ? String(stats.uploaded_events) : '0'],
				[_('Uploaded Volume'), qos.formatBytes(stats.uploaded_bytes || 0)],
				[_('Last Archive'), stats.last_upload_ts ? fmtClock(stats.last_upload_ts) : '—'],
				[_('Failed / Rolled'), (stats.failed_uploads || 0) + ' / ' + (stats.evicted || 0)]
			];
			parts.push(E('div', { class: 'aq-storage-box' }, [
				E('div', { style: 'margin-bottom:8px' }, [
					qos.meterBar(buf, Math.max(1, cap), pct < (cfg.watermark_pct || 85))
				]),
				E('div', { class: 'aq-syslog-grid', style: 'margin:0' }, metrics.map(function(m) {
					return E('div', {}, [
						E('span', { class: 'aq-note', style: 'margin:0' }, [m[0]]),
						E('strong', { class: 'aq-mono' }, [m[1]])
					]);
				})),
				stats.last_file ? E('div', { class: 'aq-note aq-mono', style: 'margin:8px 0 0' }, [
					_('Last uploaded archive:') + ' ' + stats.last_file
				]) : null
			]));
		}
		dom.content(statusEl, parts);
	}

	function update(st) {
		var replaceForm = !draft || (!dirty && current && JSON.stringify(current.config) !== JSON.stringify(st.config));
		current = st;
		if (replaceForm) renderForm(st.config || {});
		renderStatus(st);
		syncButtons();
	}

	function refresh(audit) {
		if (audit) ready = !!(audit.dpi && audit.dpi.available && audit.config && audit.config.enabled);
		if (pending || busy) return;
		pending = true;
		var id = revision;
		return callStatus().then(function(st) {
			if (id === revision && st && st.ok !== false)
				update(st);
		}).catch(function() {
			dom.content(badge, [qos.badge(_('Cannot read NAS archive status'), 'warn')]);
		}).finally(function() {
			pending = false;
		});
	}

	return { node: node, refresh: refresh };
}

return baseclass.extend({ create: create });
