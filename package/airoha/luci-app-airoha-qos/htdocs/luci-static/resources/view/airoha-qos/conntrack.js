// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require dom';
'require ui';
'require view';
'require airoha-qos.common as qos';

return view.extend({
	handleSaveApply: null,
	handleSave: null,
	handleReset: null,

	load: function() {
		return qos.callHostHints().catch(function() { return {}; });
	},

	render: function(rawHints) {
		var hints = qos.normalizeHints(rawHints);
		var liveMount = E('div');
		var initQuery = '';
		try {
			var sp = new URLSearchParams(window.location.search || '');
			initQuery = sp.get('q') || '';
		} catch (e) {}
		var searchQuery = initQuery;
		var queueFilter = 'all';
		var sortBy = 'rate';
		var prevBytes = {};
		var prevPkts = {};
		var prevTsMs = 0;
		var lastData = null;
		var lastRefresh = null;

		function resolveClient(flow) {
			var srcIp = String(flow.src || '').toLowerCase();
			var dstIp = String(flow.dst || '').toLowerCase();
			var mac = String(flow.mac || '').toLowerCase();
			var rec = (mac && hints[mac]) || hints._byIp[srcIp] || hints._byIp[dstIp];
			return {
				mac: mac || (rec ? rec.mac : ''),
				name: rec && rec.name ? rec.name : '',
				ip: hints._byIp[srcIp] ? flow.src : (hints._byIp[dstIp] ? flow.dst : flow.src)
			};
		}

		function doReclassify(flow, cosStr) {
			qos.callReclassify(flow.family, flow.proto_num, flow.src, flow.sport, flow.dst, flow.dport, String(cosStr))
				.then(function(res) {
					if (res && res.ok)
						ui.addNotification(null, E('p', {}, [
							cosStr === 'clear'
								? _('Cleared manual queue pin for %s:%d').format(flow.src, flow.sport)
								: _('Pinned %s:%d → %s:%d to Q%s and synchronized PPE2 offload.').format(flow.src, flow.sport, flow.dst, flow.dport, cosStr)
						]), 'info');
					else
						ui.addNotification(null, E('p', {}, [_('Reclassify failed: %s').format(res ? res.error : '')]), 'warning');
					if (lastRefresh) lastRefresh();
				}).catch(function(err) {
					ui.addNotification(null, E('p', {}, [err.message || String(err)]), 'error');
				});
		}

		function doConsoleBoost(client) {
			qos.callQuickConsoleBoost(client.ip, client.mac, client.name || client.ip, 6, false).then(function(res) {
				if (res && res.ok)
					ui.addNotification(null, E('p', {}, [_('Console Game UDP Boost (UDP ≠ 80,443 → Q6) activated for %s.').format(client.name || client.ip)]), 'info');
				else
					ui.addNotification(null, E('p', {}, [_('Console boost failed: %s').format(res ? res.error : '')]), 'warning');
				if (lastRefresh) lastRefresh();
			}).catch(function(err) {
				ui.addNotification(null, E('p', {}, [err.message || String(err)]), 'error');
			});
		}

		function openHostLimitModal(client) {
			var inpMac = E('input', { type: 'text', value: client.mac || '', placeholder: 'aa:bb:cc:dd:ee:ff' });
			var inpName = E('input', { type: 'text', value: client.name || '' });
			var inpDown = E('input', { type: 'number', min: '0', max: '32767999', step: '1000', value: '50000', placeholder: '0 = unlimited' });
			var inpUp = E('input', { type: 'number', min: '0', max: '32767999', step: '1000', value: '10000', placeholder: '0 = unlimited' });

			ui.showModal(_('Quick Per-Device Hardware Rate Limit (ASIC MAC Bucket)'), [
				E('div', { class: 'aq-cat-modal' }, [
					E('p', { class: 'aq-note', style: 'margin:0' }, [
						_('Programs one of the 32 hardware Host Policing MAC buckets directly into Airoha QDMA (0% CPU, persists across reboot). Set 0 for unlimited (stats only).')
					]),
					E('div', { class: 'aq-cat-form-grid' }, [
						E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('Device MAC')]), inpMac]),
						E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('Remark / Hostname')]), inpName]),
						E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('Download Limit (kbps)')]), inpDown]),
						E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('Upload Limit (kbps)')]), inpUp])
					]),
					E('div', { class: 'aq-cat-footer' }, [
						E('button', {
							type: 'button', class: 'btn cbi-button cbi-button-remove',
							click: function() {
								var v = qos.validUnicastMac(inpMac.value);
								if (v !== true) { ui.addNotification(null, E('p', {}, [v]), 'warning'); return; }
								qos.callQuickHostLimit(inpMac.value.trim(), inpName.value.trim(), 0, 0, true).then(function(res) {
									ui.hideModal();
									if (res && res.ok === false)
										ui.addNotification(null, E('p', {}, [_('Failed: %s').format(res.error || '')]), 'warning');
									else
										ui.addNotification(null, E('p', {}, [_('Removed hardware MAC rate limit for %s.').format(inpMac.value.trim())]), 'info');
								}).catch(function(err) {
									ui.hideModal();
									ui.addNotification(null, E('p', {}, [_('Failed: %s').format(err && err.message ? err.message : String(err))]), 'error');
								});
							}
						}, [_('Remove Limit')]),
						E('button', { type: 'button', class: 'btn cbi-button', click: ui.hideModal }, [_('Cancel')]),
						E('button', {
							type: 'button', class: 'btn cbi-button cbi-button-apply',
							click: function() {
								var v = qos.validUnicastMac(inpMac.value);
								if (v !== true) { ui.addNotification(null, E('p', {}, [v]), 'warning'); return; }
								qos.callQuickHostLimit(inpMac.value.trim(), inpName.value.trim(),
									parseInt(inpUp.value, 10) || 0, parseInt(inpDown.value, 10) || 0, false)
									.then(function(res) {
										ui.hideModal();
										if (res && res.ok)
											ui.addNotification(null, E('p', {}, [_('Hardware MAC limit applied to %s.').format(inpMac.value.trim())]), 'info');
										else
											ui.addNotification(null, E('p', {}, [_('Failed: %s').format(res ? res.error : '')]), 'warning');
									}).catch(function(err) {
										ui.hideModal();
										ui.addNotification(null, E('p', {}, [_('Failed: %s').format(err && err.message ? err.message : String(err))]), 'error');
									});
							}
						}, [_('Apply Hardware Limit')])
					])
				])
			]);
		}

		var searchInput = E('input', {
			type: 'search',
			value: initQuery,
			placeholder: _('Multi-token filter: IP, port, SNI, app, MAC, Q6, hw, bt…'),
			input: function(ev) { searchQuery = ev.target.value; if (lastData) renderTable(lastData); }
		});
		var filterSel = E('select', {
			change: function(ev) { queueFilter = ev.target.value; if (lastData) renderTable(lastData); }
		}, [
			E('option', { value: 'all' }, [_('All Connections')]),
			E('option', { value: 'dpi' }, [_('DPI / SNI Matched')]),
			E('option', { value: 'hw' }, [_('HW Offloaded Only')]),
			E('option', { value: 'bt' }, [_('BT / P2P Detected')]),
			E('option', { value: 'manual' }, [_('Manually Pinned')]),
			E('option', { value: 'q7' }, ['Q7']),
			E('option', { value: 'q6' }, ['Q6']),
			E('option', { value: 'q5' }, ['Q5']),
			E('option', { value: 'q4' }, ['Q4']),
			E('option', { value: 'q3' }, ['Q3']),
			E('option', { value: 'q2' }, ['Q2']),
			E('option', { value: 'q1' }, ['Q1']),
			E('option', { value: 'q0' }, ['Q0'])
		]);
		var sortSel = E('select', {
			change: function(ev) { sortBy = ev.target.value; if (lastData) renderTable(lastData); }
		}, [
			E('option', { value: 'rate' }, [_('Sort: Live Rate')]),
			E('option', { value: 'bytes' }, [_('Sort: Total Bytes')]),
			E('option', { value: 'pps' }, [_('Sort: Live PPS')]),
			E('option', { value: 'cos' }, [_('Sort: Queue Priority')])
		]);

		var tableWrap = E('div');
		var summaryBadge = E('span', { class: 'aq-badge' }, ['0']);
		var tipNote = E('p', { class: 'aq-note', style: 'margin-top:10px' }, [
			_('Tip: Clicking Q6 / Q2 / Q0 writes the upper ct->mark bits in kmod-airoha-dpi and seamlessly re-installs the flow into PPE2 hardware with the new queue. Hardware-offloaded flows show cumulative conntrack counters synced periodically; live rate reflects conntrack byte deltas.')
		]);

		function syncDpiControls(dpiAvail) {
			Array.prototype.forEach.call(filterSel.options, function(opt) {
				if (opt.value === 'dpi' || opt.value === 'bt' || opt.value === 'manual') {
					opt.hidden = !dpiAvail;
					opt.disabled = !dpiAvail;
				}
			});
			if (!dpiAvail && (queueFilter === 'dpi' || queueFilter === 'bt' || queueFilter === 'manual')) {
				queueFilter = 'all';
				filterSel.value = 'all';
			}
			tipNote.textContent = dpiAvail
				? _('Tip: Clicking Q6 / Q2 / Q0 writes the upper ct->mark bits in kmod-airoha-dpi and seamlessly re-installs the flow into PPE2 hardware with the new queue. Hardware-offloaded flows show cumulative conntrack counters synced periodically; live rate reflects conntrack byte deltas.')
				: _('Tip: Pure hardware QoS mode (kmod-airoha-dpi not loaded). Use Game boost or Limit for hardware console UDP priority and ASIC MAC Host Policing.');
		}
		syncDpiControls(false);

		function renderTable(data) {
			lastData = data;
			var dpiAvail = !!(data && data.dpi_available);
			syncDpiControls(dpiAvail);
			var nowMs = data.uptime_ms || Date.now();
			var dtSec = (prevTsMs > 0 && nowMs > prevTsMs) ? ((nowMs - prevTsMs) / 1000) : 0;
			var nextBytes = {}, nextPkts = {};
			var tokens = String(searchQuery || '').trim().toLowerCase().split(/\s+/).filter(Boolean);

			var enriched = (data.flows || []).map(function(f) {
				var fid = f.id || (f.family + '|' + f.proto_num + '|' + f.src + '|' + f.sport + '|' + f.dst + '|' + f.dport);
				nextBytes[fid] = f.bytes_total || 0;
				nextPkts[fid] = f.pkts_total || 0;
				var bps = 0, pps = 0;
				if (dtSec > 0.2 && prevBytes[fid] != null) {
					var db = Math.max(0, (f.bytes_total || 0) - prevBytes[fid]);
					var dp = Math.max(0, (f.pkts_total || 0) - prevPkts[fid]);
					bps = (db * 8) / dtSec;
					pps = dp / dtSec;
				}
				var cli = resolveClient(f);
				return { flow: f, cli: cli, bps: bps, pps: pps };
			});

			prevBytes = nextBytes;
			prevPkts = nextPkts;
			prevTsMs = nowMs;

			var filtered = enriched.filter(function(item) {
				var f = item.flow;
				if (queueFilter === 'dpi' && !f.app_name && !f.host) return false;
				if (queueFilter === 'hw' && !f.offloaded) return false;
				if (queueFilter === 'bt' && !f.bt) return false;
				if (queueFilter === 'manual' && !f.manual) return false;
				if (/^q[0-7]$/.test(queueFilter) && f.cos !== parseInt(queueFilter.slice(1), 10)) return false;

				if (tokens.length) {
					var hay = [
						f.proto, f.src, f.sport, f.dst, f.dport,
						item.cli.name, item.cli.mac, f.app_name, f.host, f.source,
						f.cos >= 0 ? ('q' + f.cos) : '',
						f.offloaded ? 'hw offload' : 'cpu',
						f.bt ? 'bt p2p' : '',
						f.manual ? 'manual' : ''
					].join(' ').toLowerCase();
					for (var i = 0; i < tokens.length; i++) {
						if (hay.indexOf(tokens[i]) < 0) return false;
					}
				}
				return true;
			});

			filtered.sort(function(a, b) {
				if (sortBy === 'rate') return (b.bps - a.bps) || (b.flow.bytes_total - a.flow.bytes_total);
				if (sortBy === 'pps') return (b.pps - a.pps) || (b.flow.pkts_total - a.flow.pkts_total);
				if (sortBy === 'cos') return (b.flow.cos - a.flow.cos) || (b.flow.bytes_total - a.flow.bytes_total);
				return b.flow.bytes_total - a.flow.bytes_total;
			});

			summaryBadge.textContent = _('%d / %d flows').format(filtered.length, (data.flows || []).length);

			var canWrite = L.hasViewPermission();
			var rows = filtered.slice(0, 160).map(function(item) {
				var f = item.flow;
				var cli = item.cli;
				var flags = [];
				if (f.offloaded) flags.push(qos.badge('HW', 'good'));
				if (f.bt) flags.push(qos.badge('BT', 'danger'));
				if (f.manual) flags.push(qos.badge(_('Pin'), 'info'));

				var appLine = [];
				if (f.app_name) appLine.push(E('strong', {}, [f.app_name]));
				if (f.host) appLine.push(E('span', { class: 'aq-mono', style: 'color:var(--aq-accent)' }, [f.host]));

				return E('tr', {}, [
					E('td', { class: 'aq-wrap' }, [
						E('div', { style: 'font-weight:600' }, [cli.name || f.src]),
						E('div', { class: 'aq-mono aq-note', style: 'margin:0' }, [
							f.src + ':' + f.sport + (cli.mac ? (' · ' + cli.mac) : '')
						])
					]),
					E('td', { class: 'aq-wrap' }, [
						E('div', { class: 'aq-mono' }, [f.proto.toUpperCase() + ' ' + f.dst + ':' + f.dport]),
						appLine.length ? E('div', { style: 'display:flex;flex-wrap:wrap;gap:6px;margin-top:2px;font-size:11.5px' }, appLine) : null
					]),
					E('td', {}, [
						E('div', { style: 'display:flex;align-items:center;gap:5px;flex-wrap:wrap' }, [
							qos.queueTag(f.cos),
							E('span', { class: 'aq-note', style: 'margin:0' }, [qos.sourceLabel(f.source)])
						].concat(flags))
					]),
					E('td', { class: 'aq-mono' }, [
						E('div', { style: 'font-weight:600' }, [item.bps > 0 ? qos.formatBps(item.bps) : '0 bps']),
						E('div', { class: 'aq-note', style: 'margin:0' }, [
							'%s pps · %s'.format(item.pps.toFixed(1), qos.formatBytes(f.bytes_total))
						])
					]),
					E('td', {}, [
						canWrite ? E('div', { class: 'aq-inline-acts' }, [
							dpiAvail ? E('button', { type: 'button', class: 'aq-btn-xs' + (f.manual && f.cos === 6 ? ' is-on' : ''), title: _('Pin to Q6 (Game/Low-Latency)'), click: function() { doReclassify(f, '6'); } }, ['Q6']) : null,
							dpiAvail ? E('button', { type: 'button', class: 'aq-btn-xs' + (f.manual && f.cos === 2 ? ' is-on' : ''), title: _('Pin to Q2 (Default)'), click: function() { doReclassify(f, '2'); } }, ['Q2']) : null,
							dpiAvail ? E('button', { type: 'button', class: 'aq-btn-xs' + (f.manual && f.cos === 0 ? ' is-on' : ''), title: _('Demote to Q0 (Bulk/P2P)'), click: function() { doReclassify(f, '0'); } }, ['Q0']) : null,
							(dpiAvail && f.manual) ? E('button', { type: 'button', class: 'aq-btn-xs', title: _('Clear manual pin'), click: function() { doReclassify(f, 'clear'); } }, [qos.icon('reset', 12)]) : null,
							E('button', { type: 'button', class: 'aq-btn-xs', title: _('One-Click Console Game UDP Boost (≠80,443 → Q6)'), click: function() { doConsoleBoost(cli); } }, [_('Game')]),
							cli.mac ? E('button', { type: 'button', class: 'aq-btn-xs', title: _('Hardware MAC Rate Limit (Host Policing)'), click: function() { openHostLimitModal(cli); } }, [_('Limit')]) : null
						]) : '—'
					])
				]);
			});

			dom.content(tableWrap, [
				E('div', { class: 'aq-table-wrap' }, [
					E('table', { class: 'aq-table' }, [
						E('thead', {}, [E('tr', {}, [
							E('th', {}, [_('LAN Client')]),
							E('th', {}, [_('Remote Endpoint / App & SNI')]),
							E('th', {}, [_('Queue / Engine / State')]),
							E('th', {}, [_('Live Rate / Total')]),
							E('th', {}, [_('Instant Actions')])
						])]),
						E('tbody', {}, rows.length ? rows : [
							E('tr', {}, [E('td', { colspan: '5', class: 'aq-note' }, [_('No matching active connections.')])])
						])
					])
				])
			]);
		}

		dom.content(liveMount, [
			qos.card(_('Active Conntrack & Hardware Flow Inspector'), summaryBadge, [
				E('div', { class: 'aq-toolbar' }, [searchInput, filterSel, sortSel]),
				tableWrap,
				tipNote
			])
		]);

		return qos.setupLivePage(
			_('Live Connection & L7 DPI Inspector'),
			_('Real-time conntrack + TLS SNI / HTTP Host / OpenAppFilter inspection with one-click queue pinning, console UDP game boost, and ASIC MAC rate limiting.'),
			liveMount,
			function(data) { renderTable(data); },
			null,
			{
				interval: 2,
				cacheKey: 'ah_qos_s_v1_conntrack',
				fetcher: function() { return qos.callConntrack(120); },
				extraControls: [
					function(refreshFn) { lastRefresh = refreshFn; return null; }
				]
			}
		);
	}
});
