// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require dom';
'require form';
'require uci';
'require ui';
'require view';
'require airoha-qos.common as qos';
'require airoha-qos.npu_hook as npuHook';

var COS_LABELS = {
	'7': _('Q7 · Control / DNS / ICMP'),
	'6': _('Q6 · Games / Voice / ACK'),
	'5': _('Q5 · Interactive / Remote'),
	'4': _('Q4 · Video / Web Fast'),
	'3': _('Q3 · Web Balanced'),
	'2': _('Q2 · Default / Normal'),
	'1': _('Q1 · Elephant / CDN Bulk'),
	'0': _('Q0 · BT / P2P / Scavenger')
};

function getSampleJsonImport() {
	return JSON.stringify([
		{
			id: 'custom_geforce',
			name: _('Example Boost App'),
			cat: 'pc_game',
			domains: ['example-game.qq.com', 'match.example-game.com'],
			tcp: ['31003'],
			udp: ['17005', '27015-27030']
		},
		{
			name: _('Example Download App'),
			cat: 'download_bulk',
			domains: ['dl.example-cloud.cn'],
			tcp: [],
			udp: []
		}
	], null, 2);
}

function getSampleLinesImport() {
	return [
		_('# Format: Category | Name | Domains (;/space) | TCP | UDP'),
		_('# Categories: mobile_game / pc_game / voice_meeting / remote_desk / education / im_chat / video_live / finance / download_bulk / custom'),
		_('voice_meeting | Example Meeting | meet.example.com;rtc.example.com | 8801 | 8801-8810'),
		_('download_bulk | Example Download | dl.example.net;cdn.example.net | |')
	].join('\n');
}

function getSampleDomainsImport() {
	return [
		_('# One domain per line (supports DOMAIN-SUFFIX, *.wildcard, +.prefix)'),
		'DOMAIN-SUFFIX,pvp.qq.com',
		'*.smoba.qq.com',
		'match.example-game.cn'
	].join('\n');
}

/* Chunked loader so even 16K+ custom apps never exceed the 1 MiB ubus message limit. */
function fetchFullCatalogPaged() {
	var pageSize = 600;
	var acc = { version: '', source: '', custom: false, categories: [], apps: [] };

	function runBatches(offsets, idx) {
		if (idx >= offsets.length)
			return Promise.resolve(acc);
		var batch = offsets.slice(idx, idx + 3);
		return Promise.all(batch.map(function(off) {
			return qos.callAppCatalogFull(off, pageSize);
		})).then(function(results) {
			for (var r = 0; r < results.length; r++) {
				var res = results[r];
				if (!res || !res.ok)
					throw new Error((res && res.error) || _('Empty response'));
				var chunk = res.apps || [];
				for (var i = 0; i < chunk.length; i++)
					acc.apps.push(chunk[i]);
			}
			return runBatches(offsets, idx + 3);
		});
	}

	function nextChunk(offset) {
		return qos.callAppCatalogFull(offset, pageSize).then(function(res) {
			if (!res || !res.ok)
				throw new Error((res && res.error) || _('Empty response'));
			var chunk = res.apps || [];
			for (var i = 0; i < chunk.length; i++)
				acc.apps.push(chunk[i]);
			if (res.has_more && chunk.length > 0)
				return nextChunk(res.next_offset || (offset + chunk.length));
			return acc;
		});
	}

	return qos.callAppCatalogFull(0, pageSize).then(function(res) {
		if (!res || !res.ok)
			throw new Error((res && res.error) || _('Empty response'));
		acc.version = res.version || '';
		acc.source = res.source || '';
		acc.custom = !!res.custom;
		acc.categories = res.categories || [];
		var chunk = res.apps || [];
		for (var i = 0; i < chunk.length; i++)
			acc.apps.push(chunk[i]);
		if (!res.has_more || chunk.length === 0)
			return acc;
		var nextOff = res.next_offset || chunk.length;
		var total = Number(res.total_apps || 0);
		if (total > nextOff) {
			var offsets = [];
			for (var off = nextOff; off < total; off += pageSize)
				offsets.push(off);
			return runBatches(offsets, 0);
		}
		return nextChunk(nextOff);
	});
}

/* Split >36 KB batch imports into ubus-safe chunks (<32 KB per RPC). */
function runChunkedImport(fmt, mode, rawText, defaultCat, targetAppId, targetAppName) {
	var MAX_CHUNK_BYTES = 34000;
	var text = String(rawText || '');
	if (text.length <= MAX_CHUNK_BYTES)
		return qos.callAppCatalogImport(fmt, mode, text, defaultCat, targetAppId, targetAppName);

	var chunks = [];
	var trimmed = text.trim();
	var effFmt = fmt;
	if (effFmt === 'auto')
		effFmt = (trimmed[0] === '{' || trimmed[0] === '[') ? 'json' : 'lines';

	if (effFmt === 'json') {
		var parsed;
		try { parsed = JSON.parse(trimmed); }
		catch (e) { return Promise.resolve({ ok: false, error: _('Failed to parse JSON: please check syntax') }); }

		var rawApps = Array.isArray(parsed) ? parsed : (parsed && Array.isArray(parsed.apps) ? parsed.apps : [parsed]);
		var extraCats = (!Array.isArray(parsed) && parsed && Array.isArray(parsed.categories)) ? parsed.categories : null;
		var ver = (!Array.isArray(parsed) && parsed && parsed.version) ? parsed.version : null;

		var cur = [];
		var curLen = 64;
		for (var i = 0; i < rawApps.length; i++) {
			var s = JSON.stringify(rawApps[i]);
			if (cur.length > 0 && curLen + s.length + 2 > MAX_CHUNK_BYTES) {
				chunks.push(chunks.length === 0 && (extraCats || ver)
					? JSON.stringify({ version: ver || undefined, categories: extraCats || undefined, apps: cur })
					: JSON.stringify(cur));
				cur = [];
				curLen = 64;
			}
			cur.push(rawApps[i]);
			curLen += s.length + 2;
		}
		if (cur.length > 0) {
			chunks.push(chunks.length === 0 && (extraCats || ver)
				? JSON.stringify({ version: ver || undefined, categories: extraCats || undefined, apps: cur })
				: JSON.stringify(cur));
		}
	} else {
		var lines = text.split(/\r?\n/);
		var buf = [];
		var blen = 0;
		var lastClassLine = '';
		for (var li = 0; li < lines.length; li++) {
			var ln = lines[li];
			if (/^\s*#\s*class\s+/i.test(ln))
				lastClassLine = ln;
			if (buf.length > 0 && blen + ln.length + 1 > MAX_CHUNK_BYTES) {
				chunks.push(buf.join('\n'));
				buf = lastClassLine ? [lastClassLine] : [];
				blen = lastClassLine ? (lastClassLine.length + 1) : 0;
			}
			buf.push(ln);
			blen += ln.length + 1;
		}
		if (buf.length > 0)
			chunks.push(buf.join('\n'));
	}

	if (!chunks.length)
		return Promise.resolve({ ok: false, error: _('Import payload is empty') });

	var agg = { ok: true, format: effFmt, mode: mode, added: 0, updated: 0, skipped: 0, warnings: [], total_apps: 0, total_domains: 0, applied: false };

	function sendIdx(idx) {
		var chunkMode = (idx === 0) ? mode : 'merge';
		return qos.callAppCatalogImport(effFmt, chunkMode, chunks[idx], defaultCat, targetAppId, targetAppName).then(function(res) {
			if (!res || !res.ok)
				return res || { ok: false, error: _('Empty response') };
			agg.added += res.added || 0;
			agg.updated += res.updated || 0;
			agg.skipped += res.skipped || 0;
			agg.total_apps = res.total_apps || agg.total_apps;
			agg.total_domains = res.total_domains || agg.total_domains;
			agg.applied = !!res.applied;
			if (res.warnings && res.warnings.length && agg.warnings.length < 15)
				agg.warnings = agg.warnings.concat(res.warnings.slice(0, 15 - agg.warnings.length));
			if (idx + 1 < chunks.length)
				return sendIdx(idx + 1);
			return agg;
		});
	}

	return sendIdx(0);
}

function openCatalogManager(initialTab, onDirtyClose) {
	var state = {
		tab: initialTab === 'import' ? 'import' : 'manage',
		catalog: null,
		filterCat: '',
		query: '',
		limit: 80,
		editing: null,
		applying: null,
		dirty: false,
		busy: false,
		importResult: null
	};

	var modalRoot = E('div', { class: 'aq-cat-modal' }, [
		E('p', { class: 'aq-note' }, [_('Loading catalog…')])
	]);

	function closeModal() {
		ui.hideModal();
		if (state.dirty && typeof onDirtyClose === 'function')
			onDirtyClose();
	}

	function downloadJson() {
		if (!state.catalog)
			return;
		var doc = {
			version: state.catalog.version || 'custom',
			source: state.catalog.source || 'Airoha Curated App Signature Catalog',
			categories: state.catalog.categories || [],
			apps: state.catalog.apps || []
		};
		var blob = new Blob([JSON.stringify(doc, null, 2) + '\n'], { type: 'application/json;charset=utf-8' });
		var url = URL.createObjectURL(blob);
		var a = E('a', { href: url, download: 'airoha-qos-app-signatures.json' });
		a.click();
		window.setTimeout(function() { URL.revokeObjectURL(url); }, 1000);
	}

	function reloadCatalog() {
		return fetchFullCatalogPaged().then(function(res) {
			state.catalog = res || { categories: [], apps: [], custom: false };
			renderModal();
		}).catch(function(err) {
			dom.content(modalRoot, [
				E('div', { class: 'aq-cat-result is-error' }, [
					_('Failed to load catalog: %s').format(err && err.message ? err.message : String(err))
				]),
				E('div', { class: 'aq-cat-footer' }, [
					E('span'),
					E('button', { type: 'button', class: 'btn cbi-button', click: closeModal }, [_('Close')])
				])
			]);
		});
	}

	function buildManagePanel(cats, catNameMap, catCosMap, apps) {
		var canWrite = L.hasViewPermission();
		var listMount = E('div', { class: 'aq-cat-list-wrap' });
		var composing = false;

		for (var si = 0; si < apps.length; si++) {
			var sa = apps[si];
			if (sa._msearch == null) {
				sa._msearch = [
					sa.name || '',
					sa.name ? _(sa.name) : '',
					sa.id || '',
					catNameMap[sa.cat] || '',
					sa.cat || '',
					(sa.domains || []).join(' '),
					(sa.tcp || []).join(' '),
					(sa.udp || []).join(' ')
				].join(' ').toLowerCase();
			}
		}

		function renderList() {
			var qLower = (state.query || '').trim().toLowerCase();
			var filtered = apps.filter(function(a) {
				if (state.filterCat && a.cat !== state.filterCat)
					return false;
				if (!qLower)
					return true;
				return (a._msearch || '').indexOf(qLower) >= 0;
			});

			var visible = filtered.slice(0, state.limit);
			var rows = visible.map(function(a) {
				var doms = a.domains || [];
				var tcp = a.tcp || [];
				var udp = a.udp || [];
				var chips = [];
				doms.slice(0, 4).forEach(function(d) {
					chips.push(E('span', { class: 'aq-cat-chip aq-mono' }, [d]));
				});
				if (doms.length > 4)
					chips.push(E('span', { class: 'aq-cat-chip' }, [_('+%d domains').format(doms.length - 4)]));
				if (tcp.length)
					chips.push(E('span', { class: 'aq-cat-chip aq-mono' }, ['TCP: ' + tcp.slice(0, 3).join(',') + (tcp.length > 3 ? '…' : '')]));
				if (udp.length)
					chips.push(E('span', { class: 'aq-cat-chip aq-mono' }, ['UDP: ' + udp.slice(0, 3).join(',') + (udp.length > 3 ? '…' : '')]));

				return E('tr', {}, [
					E('td', { class: 'aq-wrap' }, [
						E('strong', {}, [a.name ? _(a.name) : '']),
						E('div', { class: 'aq-note', style: 'margin:2px 0 0' }, [
							_('%s · ID: %s').format(catNameMap[a.cat] || a.cat, a.id)
						])
					]),
					E('td', { class: 'aq-wrap' }, [
						E('div', { class: 'aq-cat-chips' }, chips.length ? chips : [E('span', { class: 'aq-note', style: 'margin:0' }, ['—'])])
					]),
					canWrite ? E('td', {}, [
						E('div', { style: 'display:flex;gap:6px;flex-wrap:wrap' }, [
							E('button', {
								type: 'button',
								class: 'btn cbi-button cbi-button-apply aq-btn-sm',
								click: function() {
									state.editing = null;
									state.applying = {
										match_type: 'app',
										target_id: a.id,
										label: a.name ? _(a.name) : a.id,
										cos: String(catCosMap[a.cat] != null ? catCosMap[a.cat] : 6)
									};
									renderModal();
								}
							}, [_('Apply')]),
							E('button', {
								type: 'button',
								class: 'btn cbi-button aq-btn-sm',
								click: function() {
									state.applying = null;
									state.editing = {
										orig_id: a.id,
										id: a.id,
										name: a.name,
										cat: a.cat,
										domains: doms.join('\n'),
										tcp: tcp.join(', '),
										udp: udp.join(', ')
									};
									renderModal();
								}
							}, [_('Edit')]),
							E('button', {
								type: 'button',
								class: 'btn cbi-button cbi-button-remove aq-btn-sm',
								click: function() {
									if (state.busy) return;
									if (!window.confirm(_('Remove "%s" (%s) from catalog?').format(a.name ? _(a.name) : a.id, a.id)))
										return;
									state.busy = true;
									qos.callAppCatalogDeleteApp(a.id).then(function(res) {
										state.busy = false;
										if (!res || !res.ok) {
											ui.addNotification(null, E('p', {}, [_('Delete failed: %s').format((res && res.error) ? _(res.error) : _('unknown'))]), 'error');
											return;
										}
										state.dirty = true;
										return reloadCatalog();
									}).catch(function(err) {
										state.busy = false;
										ui.addNotification(null, E('p', {}, [_('Delete error: %s').format(err && err.message ? err.message : String(err))]), 'error');
									});
								}
							}, [_('Delete')])
						])
					]) : null
				]);
			});

			if (!rows.length) {
				rows.push(E('tr', {}, [
					E('td', { colspan: canWrite ? 3 : 2, class: 'aq-note' }, [_('No matching app signatures.')])
				]));
			}

			var moreBtn = filtered.length > visible.length ? E('button', {
				type: 'button',
				class: 'btn cbi-button aq-btn-sm',
				style: 'margin:8px auto;display:flex',
				click: function() {
					state.limit = (filtered.length - visible.length > 300)
						? (state.limit + 200)
						: filtered.length;
					renderList();
				}
			}, [
				(filtered.length - visible.length > 300)
					? _('Load more (%d / %d)').format(visible.length, filtered.length)
					: _('Show all %d (showing %d)').format(filtered.length, visible.length)
			]) : null;

			var colTitle = (qLower || state.filterCat)
				? _('App / Category (%d)').format(filtered.length)
				: _('App / Category');

			dom.content(listMount, [
				E('table', { class: 'aq-table' }, [
					E('thead', {}, [
						E('tr', {}, [
							E('th', {}, [colTitle]),
							E('th', {}, [_('Signatures')]),
							canWrite ? E('th', {}, [_('Action')]) : null
						])
					]),
					E('tbody', {}, rows)
				]),
				moreBtn
			]);
		}

		var catSel = E('select', {
			change: function(ev) {
				state.filterCat = ev.target.value;
				state.limit = 80;
				renderModal();
			}
		}, [E('option', { value: '' }, [_('All Categories (%d)').format(apps.length)])].concat(cats.map(function(c) {
			return E('option', {
				value: c.id,
				title: c.desc ? _(c.desc) : null,
				selected: state.filterCat === c.id ? 'selected' : null
			}, [(c.name ? _(c.name) : c.id) + ' (' + (c.count || 0) + ')']);
		})));

		var searchInput = E('input', {
			type: 'search',
			value: state.query,
			placeholder: _('Search name, ID, domain, or port…'),
			compositionstart: function() { composing = true; },
			compositionend: function(ev) {
				composing = false;
				state.query = ev.target.value;
				state.limit = 80;
				renderList();
			},
			input: function(ev) {
				if (composing) return;
				state.query = ev.target.value;
				state.limit = 80;
				renderList();
			}
		});

		var applyCatBtn = (canWrite && state.filterCat) ? E('button', {
			type: 'button',
			class: 'btn cbi-button cbi-button-apply',
			click: function() {
				state.editing = null;
				state.applying = {
					match_type: 'category',
					target_id: state.filterCat,
					label: catNameMap[state.filterCat] || state.filterCat,
					cos: String(catCosMap[state.filterCat] != null ? catCosMap[state.filterCat] : 6)
				};
				renderModal();
			}
		}, [_('Apply Category')]) : null;

		var addBtn = canWrite ? E('button', {
			type: 'button',
			class: 'btn cbi-button cbi-button-add',
			click: function() {
				state.applying = null;
				state.editing = {
					orig_id: '',
					id: '',
					name: '',
					cat: state.filterCat || 'custom',
					domains: '',
					tcp: '',
					udp: ''
				};
				renderModal();
			}
		}, [_('+ Add App')]) : null;

		var applyNode = null;
		if (state.applying && canWrite) {
			var ap = state.applying;
			var cosSel = E('select', {}, ['7', '6', '5', '4', '3', '2', '1', '0'].map(function(v) {
				return E('option', { value: v, selected: ap.cos === v ? 'selected' : null }, [COS_LABELS[v]]);
			}));
			var apErr = E('div', { class: 'aq-cat-result is-error', style: 'display:none' });
			var confirmApBtn = E('button', {
				type: 'button',
				class: 'btn cbi-button cbi-button-apply',
				click: function() {
					if (state.busy) return;
					state.busy = true;
					confirmApBtn.disabled = true;
					apErr.style.display = 'none';
					qos.callApplyCatalogRules('upsert_rule', ap.match_type, ap.target_id, parseInt(cosSel.value, 10)).then(function(res) {
						state.busy = false;
						confirmApBtn.disabled = false;
						if (!res || !res.ok) {
							apErr.textContent = (res && res.error) ? _(res.error) : _('Apply failed');
							apErr.style.display = 'block';
							return;
						}
						state.dirty = true;
						state.applying = null;
						ui.addNotification(null, E('p', {}, [
							_('Applied "%s" → Q%d and synced to kernel DPI + dnsmasq/nftables.').format(ap.label, res.cos)
						]), 'info');
						renderModal();
					}).catch(function(err) {
						state.busy = false;
						confirmApBtn.disabled = false;
						apErr.textContent = _('Apply failed: %s').format(err && err.message ? err.message : String(err));
						apErr.style.display = 'block';
					});
				}
			}, [_('Apply to Queue')]);

			applyNode = E('div', { class: 'aq-cat-editor' }, [
				E('strong', {}, [
					ap.match_type === 'category'
						? _('Apply Category to QoS Queue: %s').format(ap.label)
						: _('Apply App to QoS Queue: %s').format(ap.label)
				]),
				E('div', { class: 'aq-cat-form-grid' }, [
					E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('Target Hardware Queue')]), cosSel])
				]),
				apErr,
				E('div', { class: 'aq-actions-row', style: 'padding-top:2px' }, [
					confirmApBtn,
					E('button', {
						type: 'button',
						class: 'btn cbi-button',
						click: function() { state.applying = null; renderModal(); }
					}, [_('Cancel')])
				])
			]);
		}

		var editorNode = null;
		if (state.editing && canWrite) {
			var ed = state.editing;
			var inpName = E('input', { type: 'text', value: ed.name || '', placeholder: _('e.g., Genshin Impact / Office App') });
			var selCat = E('select', {}, cats.map(function(c) {
				return E('option', {
					value: c.id,
					title: c.desc ? _(c.desc) : null,
					selected: (ed.cat || 'custom') === c.id ? 'selected' : null
				}, [(c.name ? _(c.name) : c.id) + ' (' + c.id + ')']);
			}));
			var inpId = E('input', { type: 'text', value: ed.id || '', placeholder: _('Optional, e.g., custom_app1') });
			var inpDoms = E('textarea', { placeholder: _('One domain per line or comma-separated; supports *.example.com and DOMAIN-SUFFIX') }, [ed.domains || '']);
			var inpTcp = E('input', { type: 'text', value: ed.tcp || '', placeholder: _('e.g., 31003, 50011-50016 (optional)') });
			var inpUdp = E('input', { type: 'text', value: ed.udp || '', placeholder: _('e.g., 8000-8100, 17005 (optional)') });
			var edErr = E('div', { class: 'aq-cat-result is-error', style: 'display:none' });

			var saveBtn = E('button', {
				type: 'button',
				class: 'btn cbi-button cbi-button-apply',
				click: function() {
					if (state.busy) return;
					state.busy = true;
					saveBtn.disabled = true;
					edErr.style.display = 'none';
					qos.callAppCatalogSaveApp(
						inpId.value.trim(),
						ed.orig_id || '',
						inpName.value.trim(),
						selCat.value,
						inpDoms.value,
						inpTcp.value.trim(),
						inpUdp.value.trim()
					).then(function(res) {
						state.busy = false;
						saveBtn.disabled = false;
						if (!res || !res.ok) {
							edErr.textContent = (res && res.error) ? _(res.error) : _('Save failed');
							edErr.style.display = 'block';
							return;
						}
						state.dirty = true;
						state.editing = null;
						ui.addNotification(null, E('p', {}, [
							res.applied
								? _('Saved "%s" and synced DPI + hardware rules.').format(res.entry.name)
								: _('Saved "%s" to custom catalog.').format(res.entry.name)
						]), 'info');
						return reloadCatalog();
					}).catch(function(err) {
						state.busy = false;
						saveBtn.disabled = false;
						edErr.textContent = _('Save error: %s').format(err && err.message ? err.message : String(err));
						edErr.style.display = 'block';
					});
				}
			}, [ed.orig_id ? _('Save Changes') : _('Save')]);

			editorNode = E('div', { class: 'aq-cat-editor' }, [
				E('strong', {}, [ed.orig_id ? _('Edit App: %s (%s)').format(ed.name, ed.orig_id) : _('Add App')]),
				E('div', { class: 'aq-cat-form-grid' }, [
					E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('App Name *')]), inpName]),
					E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('Category *')]), selCat]),
					E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('App ID (Optional)')]), inpId])
				]),
				E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('Domains (TLS SNI + dnsmasq nftset)')]), inpDoms]),
				E('div', { class: 'aq-cat-form-grid' }, [
					E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('TCP Ports')]), inpTcp]),
					E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('UDP Ports')]), inpUdp])
				]),
				edErr,
				E('div', { class: 'aq-actions-row', style: 'padding-top:2px' }, [
					saveBtn,
					E('button', {
						type: 'button',
						class: 'btn cbi-button',
						click: function() { state.editing = null; renderModal(); }
					}, [_('Cancel')])
				])
			]);
		}

		renderList();

		return [
			E('div', { class: 'aq-cat-toolbar' }, [catSel, searchInput, applyCatBtn, addBtn]),
			applyNode,
			editorNode,
			listMount
		];
	}

	function buildImportPanel(cats, apps) {
		var canWrite = L.hasViewPermission();
		var modeSel = E('select', {}, [
			E('option', { value: 'merge' }, [_('Merge & Update')]),
			E('option', { value: 'replace' }, [_('Replace All')])
		]);
		var fmtSel = E('select', {}, [
			E('option', { value: 'auto' }, [_('Auto-Detect (JSON / Lines / Domains)')]),
			E('option', { value: 'json' }, [_('JSON Catalog')]),
			E('option', { value: 'lines' }, [_('Text Lines (Cat|Name|Domains|TCP|UDP or CSV)')]),
			E('option', { value: 'domains' }, [_('Plain Domain List')])
		]);
		var defCatSel = E('select', {}, cats.map(function(c) {
			return E('option', {
				value: c.id,
				title: c.desc ? _(c.desc) : null,
				selected: c.id === 'custom' ? 'selected' : null
			}, [(c.name ? _(c.name) : c.id) + ' (' + c.id + ')']);
		}));
		var targetAppSel = E('select', {}, [
			E('option', { value: '' }, [_('Create New App (enter name on right)')])
		].concat(apps.map(function(a) {
			return E('option', { value: a.id }, [(a.name ? _(a.name) : a.id) + ' (' + a.id + ')']);
		})));
		var targetNameInp = E('input', { type: 'text', placeholder: _('For new group, e.g., Intranet') });
		var textArea = E('textarea', {
			style: 'min-height:170px',
			placeholder: _('Paste JSON, lines (Category|Name|Domains|TCP|UDP), or domains, or pick a file above…')
		});
		var fileInput = E('input', {
			type: 'file',
			accept: '.json,.cfg,.txt,.csv,.list,application/json,text/plain',
			change: function(ev) {
				var file = ev.target.files && ev.target.files[0];
				if (!file) return;
				if (file.size > 4194304) {
					state.importResult = { ok: false, error: _('File exceeds 4 MB limit.') };
					renderModal();
					return;
				}
				var reader = new FileReader();
				reader.onload = function() {
					textArea.value = String(reader.result || '');
				};
				reader.readAsText(file, 'utf-8');
			}
		});

		var targetWrap = E('div', { class: 'aq-cat-form-grid' }, [
			E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('Default Category')]), defCatSel]),
			E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('Append to Existing App (Optional)')]), targetAppSel]),
			E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('New App Name')]), targetNameInp])
		]);

		var resBox = null;
		if (state.importResult) {
			var r = state.importResult;
			if (r.ok) {
				resBox = E('div', { class: 'aq-cat-result is-good' }, [
					E('strong', {}, [
						_('Imported: %d added · %d updated · %d skipped (%d apps / %d domains)').format(
							r.added || 0,
							r.updated || 0,
							r.skipped || 0,
							r.total_apps || 0,
							r.total_domains || 0
						)
					]),
					r.applied ? E('div', {}, [_('Synced to kernel DPI, nftables, and dnsmasq.')]) : null,
					(r.warnings && r.warnings.length) ? E('div', { class: 'aq-note', style: 'margin:4px 0 0' }, [
						_('Notes: %s').format(r.warnings.slice(0, 5).map(function(w) { return _(w); }).join('; '))
					]) : null
				]);
			} else {
				resBox = E('div', { class: 'aq-cat-result is-error' }, [
					_('Import failed: %s').format(r.error ? _(r.error) : _('Unknown error'))
				]);
			}
		}

		var runBtn = canWrite ? E('button', {
			type: 'button',
			class: 'btn cbi-button cbi-button-apply',
			click: function() {
				if (state.busy) return;
				if (!textArea.value.trim()) {
					state.importResult = { ok: false, error: _('Please paste content or select a file first.') };
					renderModal();
					return;
				}
				if (modeSel.value === 'replace' && !window.confirm(_('Replace the entire catalog with imported data? You can restore defaults anytime.')))
					return;
				state.busy = true;
				runBtn.disabled = true;
				runChunkedImport(
					fmtSel.value,
					modeSel.value,
					textArea.value,
					defCatSel.value,
					targetAppSel.value,
					targetNameInp.value.trim()
				).then(function(res) {
					state.busy = false;
					runBtn.disabled = false;
					state.importResult = res || { ok: false, error: _('Empty response') };
					if (res && res.ok) {
						state.dirty = true;
						return reloadCatalog();
					}
					renderModal();
				}).catch(function(err) {
					state.busy = false;
					runBtn.disabled = false;
					state.importResult = { ok: false, error: err && err.message ? err.message : String(err) };
					renderModal();
				});
			}
		}, [_('Import & Save')]) : null;

		return [
			E('div', { class: 'aq-cat-form-grid' }, [
				E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('Import Mode')]), modeSel]),
				E('div', { class: 'aq-cat-field' }, [E('label', {}, [_('Format')]), fmtSel])
			]),
			targetWrap,
			E('div', { class: 'aq-cat-field' }, [
				E('label', {}, [_('File or Sample')]),
				E('div', { class: 'aq-cat-file-row' }, [
					fileInput,
					E('button', { type: 'button', class: 'btn cbi-button aq-btn-sm', click: function() { fmtSel.value = 'json'; textArea.value = getSampleJsonImport(); } }, [_('JSON')]),
					E('button', { type: 'button', class: 'btn cbi-button aq-btn-sm', click: function() { fmtSel.value = 'lines'; textArea.value = getSampleLinesImport(); } }, [_('Lines')]),
					E('button', { type: 'button', class: 'btn cbi-button aq-btn-sm', click: function() { fmtSel.value = 'domains'; textArea.value = getSampleDomainsImport(); } }, [_('Domains')])
				])
			]),
			E('div', { class: 'aq-cat-field' }, [
				E('label', {}, [_('Content')]),
				textArea
			]),
			resBox,
			E('div', { class: 'aq-actions-row', style: 'padding-top:2px' }, [
				runBtn,
				E('span', { class: 'aq-note', style: 'margin:0' }, [_('Validated & deduplicated; saved to /etc/airoha-qos/app_signatures.json.')])
			])
		];
	}

	function renderModal() {
		var cat = state.catalog || { categories: [], apps: [], custom: false };
		var cats = cat.categories || [];
		var apps = cat.apps || [];
		var catNameMap = {};
		var catCosMap = {};
		var domCount = 0;
		cats.forEach(function(c) {
			catNameMap[c.id] = c.name ? _(c.name) : c.id;
			catCosMap[c.id] = c.default_cos != null ? c.default_cos : 5;
		});
		apps.forEach(function(a) { domCount += (a.domains || []).length; });

		var resetBtn = (L.hasViewPermission() && cat.custom) ? E('button', {
			type: 'button',
			class: 'btn cbi-button cbi-button-reset aq-btn-sm',
			click: function() {
				if (state.busy) return;
				if (!window.confirm(_('Delete custom overrides and restore built-in catalog?')))
					return;
				state.busy = true;
				qos.callAppCatalogReset().then(function(res) {
					state.busy = false;
					if (res && res.ok) {
						state.dirty = true;
						state.editing = null;
						state.applying = null;
						state.importResult = null;
						ui.addNotification(null, E('p', {}, [_('Restored built-in catalog (%d apps).').format(res.total_apps || 0)]), 'info');
						return reloadCatalog();
					}
				}).catch(function(err) {
					state.busy = false;
					ui.addNotification(null, E('p', {}, [_('Restore failed: %s').format(err && err.message ? err.message : String(err))]), 'error');
				});
			}
		}, [_('Restore Defaults')]) : null;

		var body = state.tab === 'import'
			? buildImportPanel(cats, apps)
			: buildManagePanel(cats, catNameMap, catCosMap, apps);

		dom.content(modalRoot, [
			E('div', { class: 'aq-cat-topbar' }, [
				E('div', { class: 'aq-cat-meta' }, [
					cat.custom ? qos.badge(_('Custom Catalog'), 'warn') : qos.badge(_('Built-in Catalog'), 'good'),
					E('span', {}, [_('%d apps · %d domains').format(apps.length, domCount)]),
					cat.version ? E('span', { class: 'aq-mono' }, ['v' + cat.version]) : null
				]),
				E('div', { style: 'display:flex;gap:8px;flex-wrap:wrap' }, [
					E('button', { type: 'button', class: 'btn cbi-button aq-btn-sm', click: downloadJson }, [_('Export JSON')]),
					resetBtn
				])
			]),
			E('div', { class: 'aq-cat-tabs' }, [
				E('button', {
					type: 'button',
					class: 'aq-cat-tab' + (state.tab === 'manage' ? ' is-active' : ''),
					click: function() { state.tab = 'manage'; renderModal(); }
				}, [_('Signatures (%d)').format(apps.length)]),
				E('button', {
					type: 'button',
					class: 'aq-cat-tab' + (state.tab === 'import' ? ' is-active' : ''),
					click: function() { state.tab = 'import'; renderModal(); }
				}, [_('Batch Import')])
			])
		].concat(body).concat([
			E('div', { class: 'aq-cat-footer' }, [
				E('span', { class: 'aq-note', style: 'margin:0' }, [
					state.dirty
						? _('Catalog or rules updated; closing will refresh the page.')
						: _('Add, edit, delete, apply to queues, batch import, or export JSON.')
				]),
				E('div', {}, [
					E('button', { type: 'button', class: 'btn cbi-button cbi-button-action', click: closeModal }, [
						state.dirty ? _('Done & Refresh') : _('Close')
					])
				])
			])
		]));
	}

	ui.showModal(_('App Signature Catalog'), [modalRoot]);
	reloadCatalog();
}

function formatTtl(sec) {
	if (sec == null || !isFinite(Number(sec)) || Number(sec) < 0)
		return '—';
	var s = Math.floor(Number(sec));
	var h = Math.floor(s / 3600);
	var m = Math.floor((s % 3600) / 60);
	var rem = s % 60;
	if (h > 0)
		return h + 'h ' + m + 'm';
	if (m > 0)
		return m + 'm ' + rem + 's';
	return rem + 's';
}

function formatAge(sec) {
	if (sec == null || !isFinite(Number(sec)) || Number(sec) < 0)
		return '—';
	var s = Math.floor(Number(sec));
	if (s < 60)
		return s + 's';
	return Math.floor(s / 60) + 'm ' + (s % 60) + 's';
}

function buildDpiRollup(data, catIndex) {
	var appById = (catIndex && catIndex.appById) || {};
	var out = {
		byRawApp: {},
		byCat: {},
		byCos: {},
		oaf: { hits: 0, bytes: 0, apps: [] }
	};
	var list = (data && data.dpi_apps) || [];

	for (var i = 0; i < list.length; i++) {
		var a = list[i];
		if (!a) continue;
		var aid = String(a.app_id || '');
		var cosKey = String(a.cos != null ? a.cos : '');
		if (cosKey !== '') {
			if (!out.byCos[cosKey])
				out.byCos[cosKey] = { hits: 0, bytes: 0, apps: [] };
			out.byCos[cosKey].hits += Number(a.hits || 0);
			out.byCos[cosKey].bytes += Number(a.bytes || 0);
			out.byCos[cosKey].apps.push(a);
		}
		if (aid.indexOf('cat_') === 0) {
			var rawId = aid.slice(4);
			out.byRawApp[rawId] = a;
			var meta = appById[rawId];
			if (meta && meta.cat) {
				if (!out.byCat[meta.cat])
					out.byCat[meta.cat] = { hits: 0, bytes: 0, apps: [] };
				out.byCat[meta.cat].hits += Number(a.hits || 0);
				out.byCat[meta.cat].bytes += Number(a.bytes || 0);
				out.byCat[meta.cat].apps.push(a);
			}
		} else if (aid.indexOf('oaf_') === 0) {
			out.oaf.hits += Number(a.hits || 0);
			out.oaf.bytes += Number(a.bytes || 0);
			out.oaf.apps.push(a);
		}
	}
	return out;
}

function renderMiniHitChips(apps, maxChips) {
	if (!apps || !apps.length)
		return null;
	var lim = maxChips || 3;
	var sorted = apps.slice().sort(function(a, b) {
		return (Number(b.hits || 0) - Number(a.hits || 0)) || (Number(b.bytes || 0) - Number(a.bytes || 0));
	});
	var nodes = sorted.slice(0, lim).map(function(a) {
		var label = a.app_name ? _(a.app_name) : (a.app_id || '');
		return E('span', { class: 'aq-hit-mini', title: (a.app_id || '') + ' · ' + qos.sourceLabel(a.source) + ' · ' + qos.formatBytes(a.bytes) }, [
			label,
			E('em', {}, [String(a.hits || 0)])
		]);
	});
	if (sorted.length > lim) {
		nodes.push(E('span', { class: 'aq-hit-mini' }, [
			_('+%d more').format(sorted.length - lim)
		]));
	}
	return E('div', { class: 'aq-hit-sub' }, nodes);
}

function openRuleDrilldownModal(spec, hints, dpiAvail) {
	var state = {
		data: null,
		error: null,
		loading: true,
		tab: null,
		query: '',
		showAllApps: false,
		hitOnlyNft: false,
		autoRefresh: true,
		timer: null,
		closed: false
	};

	var modalRoot = E('div', { class: 'aq-cat-modal' }, [
		E('p', { class: 'aq-note' }, [_('Loading live hit details…')])
	]);

	function stopTimer() {
		if (state.timer != null) {
			window.clearInterval(state.timer);
			state.timer = null;
		}
	}

	function closeModal() {
		state.closed = true;
		stopTimer();
		ui.hideModal();
	}

	function resolveClient(flow) {
		var srcIp = String(flow.src || '').toLowerCase();
		var dstIp = String(flow.dst || '').toLowerCase();
		var mac = String(flow.mac || '').toLowerCase();
		var rec = (mac && hints && hints[mac]) ||
			(hints && hints._byIp && (hints._byIp[srcIp] || hints._byIp[dstIp])) || null;
		return {
			mac: mac || (rec ? rec.mac : ''),
			name: (rec && rec.name) ? rec.name : ''
		};
	}

	function availableTabs(d) {
		var tabs = [];
		var hasApps = (d.kind === 'app_rule' || d.kind === 'app_dom' || d.kind === 'oaf' || d.kind === 'dpi_dynamic');
		var hasIps = !!(d.set_elems && ((d.set_elems.v4_total || 0) + (d.set_elems.v6_total || 0) > 0 || d.kind === 'app_dom'));
		var hasNft = (d.nft_rules && d.nft_rules.length > 0) || d.kind === 'console' || d.kind === 'classify';

		if (hasApps) {
			tabs.push({
				id: 'apps',
				label: _('Matched Apps (%d)').format((d.matched_apps || []).length),
				hasData: (d.matched_apps || []).length > 0
			});
		}
		tabs.push({
			id: 'flows',
			label: _('Live Flows & Domains (%d)').format((d.flows || []).length),
			hasData: (d.flows || []).length > 0
		});
		if (hasIps) {
			var ipTot = (d.set_elems.v4_total || 0) + (d.set_elems.v6_total || 0);
			tabs.push({
				id: 'ips',
				label: _('DNS Cached IPs (%d)').format(ipTot),
				hasData: ipTot > 0
			});
		}
		if (hasNft) {
			var hitSub = (d.nft_rules || []).filter(function(r) { return (r.packets || 0) > 0; }).length;
			tabs.push({
				id: 'nft',
				label: hitSub > 0
					? _('nftables Sub-Rules (%d/%d hit)').format(hitSub, (d.nft_rules || []).length)
					: _('nftables Sub-Rules (%d)').format((d.nft_rules || []).length),
				hasData: hitSub > 0
			});
		}
		return tabs;
	}

	function pickDefaultTab(tabs) {
		for (var i = 0; i < tabs.length; i++) {
			if (tabs[i].hasData)
				return tabs[i].id;
		}
		return tabs.length ? tabs[0].id : 'flows';
	}

	function renderAppsTab(d, listMount) {
		var qLower = (state.query || '').trim().toLowerCase();
		var showAll = state.showAllApps && (d.catalog_apps || []).length > 0;
		var rows = [];

		if (!showAll) {
			var items = (d.matched_apps || []).filter(function(a) {
				if (!qLower) return true;
				var hay = [
					a.app_name, a.app_name ? _(a.app_name) : '',
					a.app_id, a.raw_id, a.source,
					(a.domains || []).join(' '),
					(a.tcp || []).join(' '),
					(a.udp || []).join(' ')
				].join(' ').toLowerCase();
				return hay.indexOf(qLower) >= 0;
			});

			rows = items.map(function(a) {
				var sigChips = [];
				(a.domains || []).forEach(function(domStr) {
					sigChips.push(E('span', { class: 'aq-cat-chip aq-mono' }, [domStr]));
				});
				if (a.tcp && a.tcp.length)
					sigChips.push(E('span', { class: 'aq-cat-chip aq-mono' }, ['TCP: ' + a.tcp.join(',')]));
				if (a.udp && a.udp.length)
					sigChips.push(E('span', { class: 'aq-cat-chip aq-mono' }, ['UDP: ' + a.udp.join(',')]));
				if (a.sig_cnt > 0)
					sigChips.push(E('span', { class: 'aq-cat-chip' }, [_('%d byte/port sigs').format(a.sig_cnt)]));

				var originTag = null;
				if (a.origin === 'oaf_overlap')
					originTag = E('span', { class: 'aq-drill-tag is-warn', title: _('Matched first by custom_oaf.cfg rule sharing overlapping domains') }, [_('OAF Priority')]);
				else if (a.origin === 'oaf')
					originTag = E('span', { class: 'aq-drill-tag is-accent' }, ['OAF']);
				else if (a.origin === 'dynamic')
					originTag = E('span', { class: 'aq-drill-tag is-accent' }, [_('Dynamic')]);

				var hitText = [];
				if ((a.hits || 0) > 0)
					hitText.push(_('%d DPI').format(a.hits));
				if ((a.port_flows || 0) > 0)
					hitText.push(_('%d port flows').format(a.port_flows));
				if (!hitText.length)
					hitText.push('0');

				return E('tr', {}, [
					E('td', { class: 'aq-wrap' }, [
						E('strong', {}, [a.app_name ? _(a.app_name) : a.app_id]),
						E('div', { class: 'aq-note', style: 'margin:2px 0 0;display:flex;flex-wrap:wrap;gap:5px;align-items:center' }, [
							E('span', { class: 'aq-mono' }, [a.app_id]),
							originTag
						])
					]),
					E('td', {}, [
						E('span', { class: 'aq-drill-tag is-good' }, [qos.sourceLabel(a.source)])
					]),
					E('td', {}, [qos.queueTag(a.cos)]),
					E('td', { class: 'aq-mono' }, [hitText.join(' · ')]),
					E('td', { class: 'aq-mono' }, [a.bytes > 0 ? qos.formatBytes(a.bytes) : '—']),
					E('td', { class: 'aq-wrap' }, [
						sigChips.length
							? E('div', { class: 'aq-cat-chips' }, sigChips)
							: E('span', { class: 'aq-note', style: 'margin:0' }, ['—'])
					])
				]);
			});

			if (!rows.length) {
				rows.push(E('tr', {}, [
					E('td', { colspan: 6, class: 'aq-note' }, [
						qLower
							? _('No matched apps fit the current search filter.')
							: _('No DPI app hits recorded for this rule yet. Traffic matched via DNS cache or ports can be checked in the adjacent tabs.')
					])
				]));
			}

			dom.content(listMount, [
				E('table', { class: 'aq-table' }, [
					E('thead', {}, [E('tr', {}, [
						E('th', {}, [_('Application')]),
						E('th', {}, [_('Engine')]),
						E('th', {}, [_('Queue')]),
						E('th', {}, [_('Hits')]),
						E('th', {}, [_('Traffic')]),
						E('th', {}, [_('Signatures')])
					])]),
					E('tbody', {}, rows)
				])
			]);
		} else {
			var allItems = (d.catalog_apps || []).filter(function(a) {
				if (!qLower) return true;
				var hay = [a.name, a.name ? _(a.name) : '', a.id, (a.domains || []).join(' ')].join(' ').toLowerCase();
				return hay.indexOf(qLower) >= 0;
			});

			rows = allItems.map(function(a) {
				var hasHit = (a.hits || 0) > 0 || (a.port_flows || 0) > 0;
				var chips = (a.domains || []).map(function(domStr) {
					return E('span', { class: 'aq-cat-chip aq-mono' }, [domStr]);
				});
				if ((a.d_cnt || 0) > (a.domains || []).length)
					chips.push(E('span', { class: 'aq-cat-chip' }, [_('+%d').format(a.d_cnt - a.domains.length)]));
				return E('tr', {}, [
					E('td', { class: 'aq-wrap' }, [
						E('strong', {}, [a.name ? _(a.name) : a.id]),
						E('div', { class: 'aq-mono aq-note', style: 'margin:2px 0 0' }, [a.id])
					]),
					E('td', {}, [
						hasHit ? qos.badge(_('Hit'), 'good') : qos.badge(_('Idle'), '')
					]),
					E('td', { class: 'aq-mono' }, [
						(a.hits || 0) > 0 ? _('%d DPI').format(a.hits) : ((a.port_flows || 0) > 0 ? _('%d port').format(a.port_flows) : '0')
					]),
					E('td', { class: 'aq-mono' }, [a.bytes > 0 ? qos.formatBytes(a.bytes) : '—']),
					E('td', { class: 'aq-mono' }, [_('%d dom · %d port').format(a.d_cnt || 0, a.p_cnt || 0)]),
					E('td', { class: 'aq-wrap' }, [chips.length ? E('div', { class: 'aq-cat-chips' }, chips) : '—'])
				]);
			});

			if (!rows.length) {
				rows.push(E('tr', {}, [
					E('td', { colspan: 6, class: 'aq-note' }, [_('No matching applications in this rule.')])
				]));
			}

			dom.content(listMount, [
				E('table', { class: 'aq-table' }, [
					E('thead', {}, [E('tr', {}, [
						E('th', {}, [_('Application')]),
						E('th', {}, [_('Status')]),
						E('th', {}, [_('Hits')]),
						E('th', {}, [_('Traffic')]),
						E('th', {}, [_('Rules')]),
						E('th', {}, [_('Sample Domains')])
					])]),
					E('tbody', {}, rows)
				])
			]);
		}
	}

	function renderFlowsTab(d, listMount) {
		var qLower = (state.query || '').trim().toLowerCase();
		var items = (d.flows || []).filter(function(f) {
			if (!qLower) return true;
			var cli = resolveClient(f);
			var hay = [
				f.proto, f.src, f.sport, f.dst, f.dport,
				cli.name, cli.mac, f.app_name, f.app_id, f.host,
				f.match_via, (f.port_apps || []).join(' ')
			].join(' ').toLowerCase();
			return hay.indexOf(qLower) >= 0;
		});

		var rows = items.map(function(f) {
			var cli = resolveClient(f);
			var appBits = [];
			if (f.app_name)
				appBits.push(E('strong', {}, [_(f.app_name)]));
			else if (f.port_apps && f.port_apps.length)
				appBits.push(E('strong', {}, [f.port_apps.map(function(n) { return _(n); }).join(' / ')]));
			if (f.host)
				appBits.push(E('span', { class: 'aq-mono', style: 'color:var(--aq-accent)' }, [f.host]));

			var badges = [
				f.cos >= 0 ? qos.queueTag(f.cos) : null,
				E('span', { class: 'aq-drill-tag is-accent' }, [qos.sourceLabel(f.match_via || f.source)]),
				f.offloaded ? qos.badge('HW', 'good') : null,
				!f.active ? E('span', { class: 'aq-drill-tag' }, [_('Recent %s').format(formatAge(f.age_s))]) : null
			];

			var ctQuery = f.host || f.app_name || f.dst || f.src || '';
			return E('tr', {}, [
				E('td', { class: 'aq-wrap' }, [
					E('div', { style: 'font-weight:600' }, [cli.name || f.src]),
					E('div', { class: 'aq-mono aq-note', style: 'margin:0' }, [
						f.src + ':' + f.sport + (cli.mac ? (' · ' + cli.mac) : '')
					])
				]),
				E('td', { class: 'aq-wrap' }, [
					E('div', { class: 'aq-mono' }, [String(f.proto || '').toUpperCase() + ' ' + f.dst + ':' + f.dport]),
					appBits.length ? E('div', { style: 'display:flex;flex-wrap:wrap;gap:6px;margin-top:2px;font-size:11.5px' }, appBits) : null
				]),
				E('td', {}, [
					E('div', { style: 'display:flex;flex-wrap:wrap;gap:4px;align-items:center' }, badges)
				]),
				E('td', { class: 'aq-mono' }, [
					E('div', { style: 'font-weight:600' }, [qos.formatBytes(f.bytes || 0)]),
					E('div', { class: 'aq-note', style: 'margin:0' }, [_('%d pkts').format(f.pkts || 0)])
				]),
				E('td', {}, [
					E('a', {
						href: L.url('admin/network/airoha_qos/conntrack') + (ctQuery ? ('?q=' + encodeURIComponent(ctQuery)) : ''),
						class: 'btn cbi-button aq-btn-sm'
					}, [_('Inspect ↗')])
				])
			]);
		});

		if (!rows.length) {
			rows.push(E('tr', {}, [
				E('td', { colspan: 5, class: 'aq-note' }, [
					qLower
						? _('No matching connections fit the current search filter.')
						: _('No active or recent connections matched this rule right now. Generate traffic for this app/rule and click Refresh.')
				])
			]));
		}

		dom.content(listMount, [
			E('table', { class: 'aq-table' }, [
				E('thead', {}, [E('tr', {}, [
					E('th', {}, [_('LAN Client')]),
					E('th', {}, [_('Remote Endpoint / Matched App & SNI')]),
					E('th', {}, [_('Queue / Match Way')]),
					E('th', {}, [_('Traffic')]),
					E('th', {}, [_('Action')])
				])]),
				E('tbody', {}, rows)
			])
		]);
	}

	function renderIpsTab(d, listMount) {
		var qLower = (state.query || '').trim().toLowerCase();
		var se = d.set_elems || { v4: [], v6: [], v4_total: 0, v6_total: 0 };
		var combined = [];
		(se.v4 || []).forEach(function(e) { combined.push({ fam: 'IPv4', ip: e.ip, expires: e.expires, flows: e.flows || 0 }); });
		(se.v6 || []).forEach(function(e) { combined.push({ fam: 'IPv6', ip: e.ip, expires: e.expires, flows: e.flows || 0 }); });

		combined.sort(function(a, b) {
			if (b.flows !== a.flows) return b.flows - a.flows;
			return (Number(b.expires || 0) - Number(a.expires || 0));
		});

		var filtered = combined.filter(function(e) {
			if (!qLower) return true;
			return (e.ip.toLowerCase().indexOf(qLower) >= 0) || (e.fam.toLowerCase().indexOf(qLower) >= 0);
		});

		var rows = filtered.map(function(e) {
			return E('tr', {}, [
				E('td', { class: 'aq-mono' }, [e.ip]),
				E('td', {}, [E('span', { class: 'aq-drill-tag' }, [e.fam])]),
				E('td', { class: 'aq-mono' }, [
					e.flows > 0 ? qos.badge(_('%d active').format(e.flows), 'good') : E('span', { class: 'aq-note', style: 'margin:0' }, ['0'])
				]),
				E('td', { class: 'aq-mono' }, [formatTtl(e.expires)]),
				E('td', {}, [
					E('a', {
						href: L.url('admin/network/airoha_qos/conntrack') + '?q=' + encodeURIComponent(e.ip),
						class: 'btn cbi-button aq-btn-sm'
					}, [_('Inspect ↗')])
				])
			]);
		});

		if (!rows.length) {
			rows.push(E('tr', {}, [
				E('td', { colspan: 5, class: 'aq-note' }, [
					_('No DNS-learned IPs cached in this queue set yet (populated automatically when LAN clients resolve domains via dnsmasq).')
				])
			]));
		}

		var capNote = ((se.v4_total || 0) > (se.v4 || []).length || (se.v6_total || 0) > (se.v6 || []).length)
			? E('p', { class: 'aq-note', style: 'padding:6px 10px;margin:0' }, [
				_('Showing most recently refreshed %d IPv4 / %d IPv6 out of %d IPv4 / %d IPv6 cached entries.').format(
					(se.v4 || []).length, (se.v6 || []).length, se.v4_total || 0, se.v6_total || 0)
			])
			: null;

		dom.content(listMount, [
			E('table', { class: 'aq-table' }, [
				E('thead', {}, [E('tr', {}, [
					E('th', {}, [_('Learned IP Address')]),
					E('th', {}, [_('Family')]),
					E('th', {}, [_('Active Flows')]),
					E('th', {}, [_('Remaining TTL')]),
					E('th', {}, [_('Action')])
				])]),
				E('tbody', {}, rows)
			]),
			capNote
		]);
	}

	function renderNftTab(d, listMount) {
		var qLower = (state.query || '').trim().toLowerCase();
		var items = (d.nft_rules || []).filter(function(r) {
			if (state.hitOnlyNft && !(r.packets > 0)) return false;
			if (!qLower) return true;
			return String(r.expr || '').toLowerCase().indexOf(qLower) >= 0;
		});

		var rows = items.map(function(r) {
			return E('tr', {}, [
				E('td', { class: 'aq-drill-expr' }, [r.expr || '—']),
				E('td', { class: 'aq-mono' }, [
					(r.packets || 0) > 0
						? E('strong', { style: 'color:var(--aq-accent)' }, [_('%d pkts').format(r.packets)])
						: _('%d pkts').format(0)
				]),
				E('td', { class: 'aq-mono' }, [qos.formatBytes(r.bytes || 0)])
			]);
		});

		if (!rows.length) {
			rows.push(E('tr', {}, [
				E('td', { colspan: 3, class: 'aq-note' }, [
					state.hitOnlyNft
						? _('No nftables sub-rules with non-zero hits yet. Uncheck "Hits only" to inspect all compiled rules.')
						: _('No nftables sub-rules bound directly to this item.')
				])
			]));
		}

		dom.content(listMount, [
			E('table', { class: 'aq-table' }, [
				E('thead', {}, [E('tr', {}, [
					E('th', {}, [_('nftables Match Expression')]),
					E('th', {}, [_('Packets')]),
					E('th', {}, [_('Traffic')])
				])]),
				E('tbody', {}, rows)
			])
		]);
	}

	function renderModal() {
		if (state.closed)
			return;
		if (state.error) {
			dom.content(modalRoot, [
				E('div', { class: 'aq-cat-result is-error' }, [state.error]),
				E('div', { class: 'aq-cat-footer' }, [
					E('span'),
					E('button', { type: 'button', class: 'btn cbi-button', click: closeModal }, [_('Close')])
				])
			]);
			return;
		}
		var d = state.data;
		if (!d) {
			dom.content(modalRoot, [
				E('p', { class: 'aq-note' }, [_('Loading live hit details…')])
			]);
			return;
		}

		var tabs = availableTabs(d);
		if (!state.tab || !tabs.some(function(t) { return t.id === state.tab; }))
			state.tab = pickDefaultTab(tabs);

		var sm = d.summary || {};
		var listMount = E('div', { class: 'aq-cat-list-wrap' });
		var composing = false;

		function renderActiveList() {
			if (state.tab === 'apps') renderAppsTab(d, listMount);
			else if (state.tab === 'ips') renderIpsTab(d, listMount);
			else if (state.tab === 'nft') renderNftTab(d, listMount);
			else renderFlowsTab(d, listMount);
		}

		var searchInput = E('input', {
			type: 'search',
			value: state.query,
			placeholder: _('Filter apps, domains, IPs, ports, or LAN hosts…'),
			compositionstart: function() { composing = true; },
			compositionend: function(ev) {
				composing = false;
				state.query = ev.target.value;
				renderActiveList();
			},
			input: function(ev) {
				if (composing) return;
				state.query = ev.target.value;
				renderActiveList();
			}
		});

		var extraControls = [];
		if (state.tab === 'apps' && (d.catalog_apps || []).length > 0) {
			extraControls.push(E('button', {
				type: 'button',
				class: 'btn cbi-button aq-btn-sm' + (!state.showAllApps ? ' cbi-button-apply' : ''),
				click: function() { state.showAllApps = false; renderModal(); }
			}, [_('Hit Only (%d)').format((d.matched_apps || []).length)]));
			extraControls.push(E('button', {
				type: 'button',
				class: 'btn cbi-button aq-btn-sm' + (state.showAllApps ? ' cbi-button-apply' : ''),
				click: function() { state.showAllApps = true; renderModal(); }
			}, [_('All Covered (%d)').format((d.catalog_apps || []).length)]));
		}
		if (state.tab === 'nft' && (d.nft_rules || []).length > 0) {
			var chk = E('input', {
				type: 'checkbox',
				checked: state.hitOnlyNft ? 'checked' : null,
				change: function(ev) { state.hitOnlyNft = !!ev.target.checked; renderActiveList(); }
			});
			extraControls.push(E('label', { class: 'aq-drill-check' }, [chk, _('Hits only')]));
		}

		var kpiNodes = [
			E('div', { class: 'aq-drill-kpi' }, [
				E('div', { class: 'aq-drill-kpi-lbl' }, [_('Kernel DPI Hits')]),
				E('div', { class: 'aq-drill-kpi-val' }, [_('%d hits').format(sm.dpi_hits || 0)]),
				E('div', { class: 'aq-drill-kpi-sub' }, [sm.dpi_bytes > 0 ? _('Initial %s').format(qos.formatBytes(sm.dpi_bytes)) : '—'])
			]),
			E('div', { class: 'aq-drill-kpi' }, [
				E('div', { class: 'aq-drill-kpi-lbl' }, [
					sm.hw_available ? _('Group Meter Traffic') : ((d.kind === 'console' || d.kind === 'classify') ? _('nftables Sub-Rules') : _('Matched Apps'))
				]),
				E('div', { class: 'aq-drill-kpi-val' }, [
					sm.hw_available
						? qos.formatBytes(sm.hw_total_bytes || 0)
						: ((d.kind === 'console' || d.kind === 'classify')
							? String(sm.subrules_count || 0)
							: (sm.dpi_apps_total > 0 ? (String(sm.dpi_apps_hit || 0) + ' / ' + String(sm.dpi_apps_total)) : String(sm.dpi_apps_hit || 0)))
				]),
				E('div', { class: 'aq-drill-kpi-sub' }, [
					sm.hw_available
						? _('↑ %s · ↓ %s').format(qos.formatBytes(sm.hw_ul_bytes || 0), qos.formatBytes(sm.hw_dl_bytes || 0))
						: ((d.kind === 'console' || d.kind === 'classify') ? _('Active rule instances') : _('Per-app breakdown'))
				])
			]),
			E('div', { class: 'aq-drill-kpi' }, [
				E('div', { class: 'aq-drill-kpi-lbl' }, [_('Matched Apps / Flows')]),
				E('div', { class: 'aq-drill-kpi-val' }, [
					sm.dpi_apps_total > 0
						? _('%d/%d · %d flows').format(sm.dpi_apps_hit || 0, sm.dpi_apps_total, sm.flows_total || 0)
						: _('%d flows').format(sm.flows_total || 0)
				]),
				E('div', { class: 'aq-drill-kpi-sub' }, [_('Active & recent DPI flows')])
			]),
			E('div', { class: 'aq-drill-kpi' }, [
				E('div', { class: 'aq-drill-kpi-lbl' }, [_('nftables / DNS Cache')]),
				E('div', { class: 'aq-drill-kpi-val' }, [_('%d pkts').format(sm.nft_packets || 0)]),
				E('div', { class: 'aq-drill-kpi-sub' }, [
					((sm.set_v4_total || 0) + (sm.set_v6_total || 0) > 0)
						? _('%s · %d v4 / %d v6').format(qos.formatBytes(sm.nft_bytes || 0), sm.set_v4_total || 0, sm.set_v6_total || 0)
						: qos.formatBytes(sm.nft_bytes || 0)
				])
			])
		];

		var updatedStr = new Date().toTimeString().slice(0, 8);
		var autoChk = E('input', {
			type: 'checkbox',
			checked: state.autoRefresh ? 'checked' : null,
			change: function(ev) {
				state.autoRefresh = !!ev.target.checked;
				if (state.autoRefresh) startTimer();
				else stopTimer();
			}
		});

		var prevListWrap = modalRoot.querySelector('.aq-cat-list-wrap');
		var prevScrollTop = prevListWrap ? prevListWrap.scrollTop : 0;

		renderActiveList();

		dom.content(modalRoot, [
			E('div', { class: 'aq-cat-topbar' }, [
				E('div', { class: 'aq-cat-meta' }, [
					d.cos >= 0 ? qos.queueTag(d.cos) : null,
					E('strong', {}, [spec.title || d.title || '']),
					spec.subtitle ? E('span', { class: 'aq-note', style: 'margin:0' }, [spec.subtitle]) : null
				]),
				E('div', { style: 'display:flex;gap:8px;align-items:center;flex-wrap:wrap' }, [
					E('span', { class: 'aq-note', style: 'margin:0' }, [_('Updated %s').format(updatedStr)]),
					E('label', { class: 'aq-drill-check' }, [autoChk, _('Auto 4s')]),
					E('button', {
						type: 'button',
						class: 'btn cbi-button aq-btn-sm',
						disabled: state.loading ? 'disabled' : null,
						click: function() { loadDetail(true); }
					}, [state.loading ? _('Refreshing…') : _('Refresh')])
				])
			]),
			E('div', { class: 'aq-drill-kpis' }, kpiNodes),
			E('div', { class: 'aq-cat-tabs' }, tabs.map(function(t) {
				return E('button', {
					type: 'button',
					class: 'aq-cat-tab' + (state.tab === t.id ? ' is-active' : ''),
					click: function() { state.tab = t.id; renderModal(); }
				}, [t.label]);
			})),
			E('div', { class: 'aq-cat-toolbar' }, [searchInput].concat(extraControls)),
			listMount,
			E('div', { class: 'aq-cat-footer' }, [
				E('span', { class: 'aq-note', style: 'margin:0' }, [
					_('Live hardware/kernel counters combine First-Packet DPI (/proc/net/airoha_dpi), conntrack, and fw4 nftables.')
				]),
				E('div', { style: 'display:flex;gap:8px;flex-wrap:wrap' }, [
					dpiAvail ? E('a', {
						href: L.url('admin/network/airoha_qos/audit'),
						class: 'btn cbi-button aq-btn-sm'
					}, [_('Hardware Audit ↗')]) : null,
					E('a', {
						href: L.url('admin/network/airoha_qos/conntrack') + (d.cos >= 0 ? ('?q=q' + d.cos) : ''),
						class: 'btn cbi-button aq-btn-sm'
					}, [_('Open Connection Inspector ↗')]),
					E('button', { type: 'button', class: 'btn cbi-button cbi-button-action aq-btn-sm', click: closeModal }, [_('Close')])
				])
			])
		]);
		if (prevScrollTop > 0)
			listMount.scrollTop = prevScrollTop;
	}

	function loadDetail(manual) {
		if (state.closed)
			return;
		if (!document.body.contains(modalRoot)) {
			state.closed = true;
			stopTimer();
			return;
		}
		if (manual)
			state.loading = true;
		qos.callRuleHitsDetail(spec.kind, String(spec.id != null ? spec.id : ''), spec.cos != null ? Number(spec.cos) : -1)
			.then(function(res) {
				state.loading = false;
				if (state.closed || !document.body.contains(modalRoot)) {
					stopTimer();
					return;
				}
				if (!res || !res.ok) {
					state.error = (res && res.error) ? _(res.error) : _('Failed to load hit details');
				} else {
					state.error = null;
					state.data = res;
				}
				renderModal();
			})
			.catch(function(err) {
				state.loading = false;
				if (state.closed) return;
				state.error = _('Failed to load hit details: %s').format(err && err.message ? err.message : String(err));
				renderModal();
			});
	}

	function startTimer() {
		stopTimer();
		state.timer = window.setInterval(function() {
			if (state.closed || !document.body.contains(modalRoot)) {
				stopTimer();
				return;
			}
			var activeEl = document.activeElement;
			if (activeEl && modalRoot.contains(activeEl) && activeEl.tagName === 'INPUT' && activeEl.type === 'search')
				return;
			loadDetail(false);
		}, 4000);
	}

	ui.showModal(_('Live Rule Hit Details · %s').format(spec.title || ''), [modalRoot]);
	loadDetail(true);
	if (state.autoRefresh)
		startTimer();
}

function renderActiveRulesTable(data, catIndex, oafMeta, hints) {
	var nft = (data && data.nft) || { active: false, rules: {}, app_sets: {}, app_ip_total: 0 };
	var dpi = (data && data.dpi) || {};
	var dpiAvail = !!dpi.available;
	var auditMib = (data && data.audit_mib) || { available: false, enabled: false, groups: [], by_grp: {}, by_label: {} };
	var ruleMap = nft.rules || {};
	var appSets = nft.app_sets || {};
	var catById = (catIndex && catIndex.catById) || {};
	var appById = (catIndex && catIndex.appById) || {};
	var rollup = buildDpiRollup(data, catIndex);
	var rows = [];

	function renderTrafficCell(swBytes, hwRec) {
		var hwTot = hwRec ? Number(hwRec.total_bytes || 0) : 0;
		if (hwTot > 0) {
			return E('td', { class: 'aq-mono' }, [
				E('div', { style: 'display:flex;align-items:center;gap:5px' }, [
					E('strong', {}, [qos.formatBytes(hwTot)]),
					E('span', { class: 'aq-hw-tag', title: _('kmod-airoha-dpi group meter bytes (↑ %s / ↓ %s)').format(qos.formatBytes(hwRec.ul_bytes || 0), qos.formatBytes(hwRec.dl_bytes || 0)) }, ['DPI'])
				]),
				E('div', { class: 'aq-note', style: 'margin:0;font-size:10.5px' }, [
					'↑' + qos.formatBytes(hwRec.ul_bytes || 0) + ' ↓' + qos.formatBytes(hwRec.dl_bytes || 0)
				])
			]);
		}
		return E('td', { class: 'aq-mono' }, [swBytes > 0 ? qos.formatBytes(swBytes) : '—']);
	}

	function makeRow(cells, drillSpec) {
		var openFn = function(ev) {
			if (ev) ev.stopPropagation();
			openRuleDrilldownModal(drillSpec, hints, dpiAvail);
		};
		var btn = E('button', {
			type: 'button',
			class: 'btn cbi-button aq-btn-sm',
			click: openFn
		}, [_('Details ▸')]);
		return E('tr', {
			class: 'aq-row-drill',
			title: _('Click to inspect matched apps, domains, IPs, and active flows'),
			click: openFn
		}, cells.concat([E('td', {}, [btn])]));
	}

	/* 1. Dynamic dnsmasq nftset domain sets (per queue) */
	for (var c = 7; c >= 0; c--) {
		var dk = '__app_dom_c' + String(c);
		var ds = ruleMap[dk];
		if (!ds || !ds.instances)
			continue;
		var sc = appSets['c' + String(c)] || { v4: 0, v6: 0 };
		var dpiQ = ruleMap['__dpi_q' + String(c)] || { packets: 0, bytes: 0 };
		var cosRoll = rollup.byCos[String(c)] || { hits: 0, bytes: 0, apps: [] };
		var domTitle = _('App Domain Set (Q%d)').format(c);
		var pktParts = [];
		if ((ds.packets || 0) > 0 || !cosRoll.hits)
			pktParts.push(_('%d pkts (DNS)').format(ds.packets || 0));
		if (cosRoll.hits > 0)
			pktParts.push(_('%d DPI (%d apps)').format(cosRoll.hits, cosRoll.apps.length));
		var totBytes = Number(ds.bytes || 0) + Number(dpiQ.bytes || 0);

		rows.push(makeRow([
			E('td', {}, [E('strong', {}, [domTitle])]),
			E('td', {}, [qos.badge(_('Active'), 'good')]),
			E('td', {}, [qos.queueTag(c)]),
			E('td', { class: 'aq-wrap' }, [
				E('div', { class: 'aq-mono' }, [
					_('%d IPv4 · %d IPv6 (12h cache) + Kernel TLS SNI').format(sc.v4 || 0, sc.v6 || 0)
				]),
				renderMiniHitChips(cosRoll.apps, 3)
			]),
			E('td', { class: 'aq-mono' }, [pktParts.join(' · ')]),
			E('td', { class: 'aq-mono' }, [totBytes > 0 ? qos.formatBytes(totBytes) : qos.formatBytes(cosRoll.bytes || 0)])
		], {
			kind: 'app_dom',
			id: String(c),
			cos: c,
			title: domTitle,
			subtitle: _('%d IPv4 · %d IPv6 cached').format(sc.v4 || 0, sc.v6 || 0)
		}));
	}

	/* 2. Per-rule app_rule entries */
	uci.sections('airoha_qos', 'app_rule', function(sec) {
		var id = sec['.name'];
		var enabled = sec.enabled !== '0';
		var cos = String(sec.cos != null ? sec.cos : '6');
		var mtype = sec.match_type === 'app' ? 'app' : 'category';
		var st = ruleMap['__app_' + id] || { packets: 0, bytes: 0, instances: 0 };
		var domLive = !!(ruleMap['__app_dom_c' + cos] && ruleMap['__app_dom_c' + cos].instances > 0);
		var title, detail, dpiHitCnt = 0, dpiHitBytes = 0, hitApps = [];

		if (mtype === 'app') {
			var ap = appById[sec.app_id];
			title = _('App: %s').format(ap ? _(ap.name) : (sec.app_id || id));
			detail = ap
				? _('%d domains · %d TCP · %d UDP').format(ap.d_cnt, ap.t_cnt, ap.u_cnt)
				: _('App ID: %s').format(sec.app_id || _('Not selected'));
			var aHit = rollup.byRawApp[sec.app_id];
			if (aHit) {
				dpiHitCnt = Number(aHit.hits || 0);
				dpiHitBytes = Number(aHit.bytes || 0);
				hitApps = [aHit];
			}
		} else {
			var ct = catById[sec.category];
			title = _('Category: %s').format(ct ? (ct.name ? _(ct.name) : ct.id) : (sec.category || id));
			detail = ct
				? _('%d apps (TLS SNI + DNS nftset + ports)').format(ct.count)
				: _('Category: %s').format(sec.category || _('Not selected'));
			var cRoll = rollup.byCat[sec.category];
			if (cRoll) {
				dpiHitCnt = cRoll.hits;
				dpiHitBytes = cRoll.bytes;
				hitApps = cRoll.apps;
			}
		}

		var isLive = st.instances > 0 || domLive || dpiHitCnt > 0;
		var hitSummary = [];
		if (dpiHitCnt > 0)
			hitSummary.push(_('%d DPI (%d apps)').format(dpiHitCnt, hitApps.length));
		if (st.instances > 0)
			hitSummary.push(_('%d pkts (ports)').format(st.packets || 0));
		if (!hitSummary.length)
			hitSummary.push(_('0 hits (click to inspect)'));

		var combinedBytes = Number(dpiHitBytes || 0) + Number(st.bytes || 0);
		var hwRec = null;
		if (auditMib.available && auditMib.enabled) {
			if (mtype === 'category' && sec.category)
				hwRec = (auditMib.by_label || {})[sec.category] || null;
			else if (mtype === 'app' && sec.app_id)
				hwRec = (auditMib.by_label || {})['app_' + sec.app_id] || (auditMib.by_label || {})['app:' + sec.app_id] || null;
		}

		var limParts = [];
		var cfgUl = Number((hwRec && hwRec.ul_kbps) || sec.ul_kbps || 0);
		var cfgDl = Number((hwRec && hwRec.dl_kbps) || sec.dl_kbps || 0);
		if (cfgUl > 0) limParts.push('↑' + (cfgUl >= 1000 ? ((cfgUl / 1000).toFixed(1).replace(/\.0$/, '') + 'M') : (cfgUl + 'K')));
		if (cfgDl > 0) limParts.push('↓' + (cfgDl >= 1000 ? ((cfgDl / 1000).toFixed(1).replace(/\.0$/, '') + 'M') : (cfgDl + 'K')));

		rows.push(makeRow([
			E('td', {}, [E('strong', {}, [title])]),
			E('td', {}, [
				enabled
					? (isLive ? qos.badge(_('Active'), 'good') : qos.badge(_('Pending Apply'), 'warn'))
					: qos.badge(_('Disabled'), '')
			]),
			E('td', {}, [
				qos.queueTag(cos),
				limParts.length ? E('div', { style: 'margin-top:3px' }, [E('span', { class: 'aq-limit-tag' }, [limParts.join(' / ')])]) : null
			]),
			E('td', { class: 'aq-wrap' }, [
				E('div', { class: 'aq-mono' }, [detail]),
				renderMiniHitChips(hitApps, 3)
			]),
			E('td', { class: 'aq-mono' }, [hitSummary.join(' · ')]),
			renderTrafficCell(combinedBytes, hwRec)
		], {
			kind: 'app_rule',
			id: id,
			cos: Number(cos),
			title: title,
			subtitle: detail
		}));
	});

	/* 3. Native OpenAppFilter (custom_oaf.cfg) engine row */
	var oafAppsCnt = (oafMeta && oafMeta.app_count) || 0;
	var oafDomCnt = (oafMeta && oafMeta.dom_count) || 0;
	var oafSigCnt = (oafMeta && oafMeta.sig_count) || 0;
	if (dpiAvail && (oafAppsCnt > 0 || oafDomCnt > 0 || oafSigCnt > 0 || rollup.oaf.hits > 0)) {
		var oafTitle = _('OpenAppFilter (feature.cfg)');
		var oafDetail = _('%d apps · %d domains · %d byte/port sigs').format(oafAppsCnt, oafDomCnt, oafSigCnt);
		var oafHw = { ul_bytes: 0, dl_bytes: 0, total_bytes: 0 };
		if (auditMib.available && auditMib.enabled) {
			(auditMib.groups || []).forEach(function(g) {
				var gl = String(g.label || '');
				if (gl.indexOf('oaf_') === 0 || gl.indexOf('oaf:') === 0) {
					oafHw.ul_bytes += Number(g.ul_bytes || 0);
					oafHw.dl_bytes += Number(g.dl_bytes || 0);
					oafHw.total_bytes += Number(g.total_bytes || 0);
				}
			});
		}
		rows.push(makeRow([
			E('td', {}, [E('strong', {}, [oafTitle])]),
			E('td', {}, [dpi.available && dpi.enabled ? qos.badge(_('Active'), 'good') : qos.badge(_('Paused'), 'warn')]),
			E('td', {}, [E('span', { class: 'aq-drill-tag is-accent' }, [_('Per-Rule @Q')])]),
			E('td', { class: 'aq-wrap' }, [
				E('div', { class: 'aq-mono' }, [oafDetail]),
				renderMiniHitChips(rollup.oaf.apps, 4)
			]),
			E('td', { class: 'aq-mono' }, [
				rollup.oaf.hits > 0
					? _('%d DPI (%d apps)').format(rollup.oaf.hits, rollup.oaf.apps.length)
					: _('0 DPI hits')
			]),
			renderTrafficCell(rollup.oaf.bytes, oafHw)
		], {
			kind: 'oaf',
			id: 'oaf',
			cos: -1,
			title: oafTitle,
			subtitle: oafDetail
		}));
	}

	/* 4. Kernel Dynamic Protection (Anti-BT / Elephant / PPS Guard / Manual) */
	if (dpi.available && dpi.enabled) {
		var dynHits = (dpi.bt_hits || 0) + (dpi.elephant_hits || 0) + (dpi.pps_guard_hits || 0) + (dpi.manual_overrides || 0);
		var dynBytes = 0;
		[dpi.bt_cos != null ? dpi.bt_cos : 0, dpi.elephant_cos != null ? dpi.elephant_cos : 1].forEach(function(qIdx) {
			var r = ruleMap['__dpi_q' + String(qIdx)];
			if (r) dynBytes += Number(r.bytes || 0);
		});
		var dynHw = { ul_bytes: 0, dl_bytes: 0, total_bytes: 0 };
		if (auditMib.available && auditMib.enabled) {
			['25', '26', '27', '28'].forEach(function(gk) {
				var gr = (auditMib.by_grp || {})[gk];
				if (gr) {
					dynHw.ul_bytes += Number(gr.ul_bytes || 0);
					dynHw.dl_bytes += Number(gr.dl_bytes || 0);
					dynHw.total_bytes += Number(gr.total_bytes || 0);
				}
			});
		}
		var dynTitle = _('Dynamic DPI Protection (BT / Elephant / PPS)');
		var dynDetail = _('Anti-BT %d · Elephant %d · PPS Guard %d · Manual %d').format(
			dpi.bt_hits || 0, dpi.elephant_hits || 0, dpi.pps_guard_hits || 0, dpi.manual_overrides || 0);
		rows.push(makeRow([
			E('td', {}, [E('strong', {}, [dynTitle])]),
			E('td', {}, [qos.badge(_('Active'), 'good')]),
			E('td', {}, [E('span', { class: 'aq-drill-tag' }, ['Q0/Q1/Q2'])]),
			E('td', { class: 'aq-mono aq-wrap' }, [dynDetail]),
			E('td', { class: 'aq-mono' }, [_('%d hits').format(dynHits)]),
			renderTrafficCell(dynBytes, dynHw)
		], {
			kind: 'dpi_dynamic',
			id: 'dpi_dynamic',
			cos: -1,
			title: dynTitle,
			subtitle: dynDetail
		}));
	}

	/* 5. Console game boost entries */
	uci.sections('airoha_qos', 'console_game', function(sec) {
		var id = sec['.name'];
		var enabled = sec.enabled !== '0';
		var cos = String(sec.cos != null ? sec.cos : '6');
		var st = ruleMap['__console_' + id] || { packets: 0, bytes: 0, instances: 0 };
		var conTitle = _('Console: %s').format(sec.name || sec.ip || sec.mac || id);
		var conDetail = (sec.ip || sec.mac || '') + ' · UDP ' + (sec.exclude_ports || '!=80,443');
		rows.push(makeRow([
			E('td', {}, [E('strong', {}, [conTitle])]),
			E('td', {}, [
				enabled
					? (st.instances > 0 ? qos.badge(_('Active'), 'good') : qos.badge(_('Pending Apply'), 'warn'))
					: qos.badge(_('Disabled'), '')
			]),
			E('td', {}, [qos.queueTag(cos)]),
			E('td', { class: 'aq-mono aq-wrap' }, [conDetail]),
			E('td', { class: 'aq-mono' }, [_('%d pkts').format(st.packets || 0)]),
			E('td', { class: 'aq-mono' }, [qos.formatBytes(st.bytes || 0)])
		], {
			kind: 'console',
			id: id,
			cos: Number(cos),
			title: conTitle,
			subtitle: conDetail
		}));
	});

	/* 6. Custom classify entries */
	uci.sections('airoha_qos', 'classify', function(sec) {
		var id = sec['.name'];
		var enabled = sec.enabled !== '0';
		var cos = String(sec.cos != null ? sec.cos : '6');
		var st = ruleMap[id] || { packets: 0, bytes: 0, instances: 0 };
		var parts = [];
		if (sec.proto && sec.proto !== 'any') parts.push(sec.proto.toUpperCase());
		if (sec.src_ip) parts.push('src ' + sec.src_ip);
		if (sec.dst_port) parts.push('dport ' + sec.dst_port);
		var clsTitle = sec.name ? _(sec.name) : id;
		var clsDetail = parts.length ? parts.join(' · ') : '—';
		rows.push(makeRow([
			E('td', {}, [E('strong', {}, [clsTitle])]),
			E('td', {}, [
				enabled
					? (st.instances > 0 ? qos.badge(_('Active'), 'good') : qos.badge(_('Pending Apply'), 'warn'))
					: qos.badge(_('Disabled'), '')
			]),
			E('td', {}, [qos.queueTag(cos)]),
			E('td', { class: 'aq-mono aq-wrap' }, [clsDetail]),
			E('td', { class: 'aq-mono' }, [_('%d pkts').format(st.packets || 0)]),
			E('td', { class: 'aq-mono' }, [qos.formatBytes(st.bytes || 0)])
		], {
			kind: 'classify',
			id: id,
			cos: Number(cos),
			title: clsTitle,
			subtitle: clsDetail
		}));
	});

	if (!rows.length) {
		rows.push(E('tr', {}, [
			E('td', { colspan: 7, class: 'aq-note' }, [
				_('No app signature or custom rules applied yet. Click "Apply Full Catalog" above or add rules in the tables below.')
			])
		]));
	}

	return qos.card(_('Active App & Classification Rules (Live Hits)'),
		qos.badge(_('%d rules').format(rows.length), nft.active ? 'good' : ''),
		[
			E('p', { class: 'aq-note', style: 'margin:0 0 8px' }, [
				_('Click any rule row or "Details ▸" to drill down into matched apps, TLS SNI domains, DNS-cached IPs, live connections, and per-rule nftables hit counters.')
			]),
			E('div', { class: 'aq-table-wrap' }, [
				E('table', { class: 'aq-table' }, [
					E('thead', {}, [
						E('tr', {}, [
							E('th', {}, [_('Rule')]),
							E('th', {}, [_('Status')]),
							E('th', {}, [_('Queue')]),
							E('th', {}, [_('Match & Hit Preview')]),
							E('th', {}, [_('Hits / Packets')]),
							E('th', {}, [_('Traffic')]),
							E('th', {}, [_('Action')])
						])
					]),
					E('tbody', {}, rows)
				])
			])
		]);
}

return view.extend({
	load: function() {
		var loadCatalogSafe = qos.fetchAppCatalog().then(function(res) {
			if (res && Array.isArray(res.apps) && res.apps.length)
				return res;
			throw new Error('fallback');
		}).catch(function() {
			return fetchFullCatalogPaged().then(function(full) {
				var dt = 0, pt = 0;
				var apps = (full.apps || []).map(function(a) {
					var dc = (a.domains || []).length, tc = (a.tcp || []).length, uc = (a.udp || []).length;
					dt += dc; pt += tc + uc;
					return { id: a.id, name: a.name, cat: a.cat, qos_class: a.qos_class, d_cnt: dc, t_cnt: tc, u_cnt: uc };
				});
				return { version: full.version, source: full.source, custom: !!full.custom, domain_total: dt, port_total: pt, categories: full.categories || [], apps: apps };
			}).catch(function() { return { categories: [], apps: [] }; });
		});
		return Promise.all([
			uci.load('airoha_qos'),
			qos.callOafGet().catch(function() { return { ok: false, text: '' }; }),
			loadCatalogSafe,
			qos.callHostHints().catch(function() { return {}; })
		]);
	},

	render: function(loaded) {
		var oafInit = loaded[1] || {};
		var catalog = loaded[2] || { categories: [], apps: [] };
		var hints = qos.normalizeHints(loaded[3]);

		var catById = {};
		var catLabelById = {};
		var appById = {};
		(catalog.categories || []).forEach(function(c) {
			catById[c.id] = c;
			catLabelById[c.id] = c.name ? _(c.name) : c.id;
		});
		var catalogApps = catalog.apps || [];
		for (var ci = 0; ci < catalogApps.length; ci++) {
			var ca = catalogApps[ci];
			appById[ca.id] = ca;
			if (ca._search == null) {
				var dispName = ca.name ? _(ca.name) : ca.id;
				var cname = catLabelById[ca.cat] || ca.cat || '';
				ca._dispName = dispName;
				ca._search = (String(ca.name || '') + ' ' + dispName + ' ' + ca.id + ' ' + cname + ' ' + (ca.cat || '')).toLowerCase();
			}
		}
		var catIndex = {
			catById: catById,
			appById: appById,
			appCount: (catalog.apps || []).length,
			domainTotal: catalog.domain_total || 0,
			portTotal: catalog.port_total || 0,
			custom: !!catalog.custom
		};

		var statusMount = E('div');
		var liveMount = E('div');
		var npuBadgeMount = E('span', { style: 'display:inline-flex;align-items:center' });
		var refreshNpuBadge = npuHook.mountBadge(npuBadgeMount, ['dpi'], _('OpenNPU DPI'));
		var oafArea = E('textarea', { class: 'aq-oaf-area', spellcheck: 'false' }, [oafInit.text || '']);
		var oafBadge = E('span', { class: 'aq-badge aq-info' }, [
			_('%d domains · %d byte sigs · %d apps').format(oafInit.dom_count || 0, oafInit.sig_count || 0, oafInit.app_count || 0)
		]);
		var oafMsg = E('div', { class: 'aq-note' }, [
			oafInit.custom ? _('Active file: %s (custom)').format(oafInit.path || '/etc/airoha-qos/custom_oaf.cfg')
				: _('Active file: built-in defaults (saving creates /etc/airoha-qos/custom_oaf.cfg)')
		]);

		var oafMeta = {
			dom_count: oafInit.dom_count || 0,
			sig_count: oafInit.sig_count || 0,
			app_count: oafInit.app_count || 0
		};

		function saveOaf() {
			qos.callOafSave(oafArea.value).then(function(res) {
				if (res && res.ok) {
					oafMeta.dom_count = res.dom_count || 0;
					oafMeta.sig_count = res.sig_count || 0;
					oafMeta.app_count = res.app_count || 0;
					oafBadge.textContent = _('%d domains · %d byte sigs · %d apps').format(oafMeta.dom_count, oafMeta.sig_count, oafMeta.app_count);
					oafMsg.textContent = (res.warnings && res.warnings.length)
						? _('Hot-reloaded with warnings: %s').format(res.warnings.slice(0, 3).join(' | '))
						: _('Hot-reloaded into kmod-airoha-dpi cleanly with zero connection drops.');
					ui.addNotification(null, E('p', {}, [_('OpenAppFilter rules saved and hot-reloaded into kernel DPI engine.')]), 'info');
				} else {
					ui.addNotification(null, E('p', {}, [_('OAF save failed: %s').format(res ? res.error : '')]), 'error');
				}
			}).catch(function(err) {
				ui.addNotification(null, E('p', {}, [err.message || String(err)]), 'error');
			});
		}

		function resetOaf() {
			qos.callOafReset().then(function(res) {
				if (res && res.ok) {
					oafArea.value = res.text || '';
					ui.addNotification(null, E('p', {}, [_('Restored default OpenAppFilter signatures.')]), 'info');
				} else {
					ui.addNotification(null, E('p', {}, [_('Failed: %s').format((res && res.error) ? res.error : _('Unknown error'))]), 'error');
				}
			}).catch(function(err) {
				ui.addNotification(null, E('p', {}, [err && err.message ? err.message : String(err)]), 'error');
			});
		}

		var canWrite = L.hasViewPermission();
		var oafSaveBtn = E('button', { type: 'button', class: 'btn cbi-button cbi-button-apply aq-btn-sm', disabled: 'disabled', click: saveOaf }, [_('Save & Hot-Reload DPI')]);
		var oafResetBtn = E('button', { type: 'button', class: 'btn cbi-button aq-btn-sm', disabled: 'disabled', click: resetOaf }, [_('Restore Default OAF Rules')]);
		var oafNoDpiNote = E('div', { class: 'aq-cat-result is-error', style: 'display:none;margin-bottom:10px' }, [
			E('strong', {}, [_('Pure Hardware QoS Mode (No Kernel DPI): ')]),
			_('OpenAppFilter byte signatures require kmod-airoha-dpi (not installed in pure hardware QoS mode).')
		]);

		var oafCard = qos.card(_('OpenAppFilter (feature.cfg) Live Signature Editor'), oafBadge, [
			oafNoDpiNote,
			E('p', { class: 'aq-note', style: 'margin-top:0' }, [
				_('Complements the visual App Signature Catalog above with native OAF byte-offset signatures (e.g. 00:33|01:66), URI literals, port ranges, and @Q0..@Q7 queue overrides. Hot-reloads atomically via RCU.')
			]),
			oafArea,
			oafMsg,
			E('div', { class: 'aq-actions-row' }, [
				oafSaveBtn,
				oafResetBtn
			])
		]);

		var dpiFormWrap = null;
		var lastDpiAvail = false;

		function renderTopLive(data) {
			var dpi = (data && data.dpi) || {};
			var dpiKnown = !!(data && data.dpi);
			var dpiAvail = dpiKnown && !!dpi.available;
			var dpiMissing = dpiKnown && !dpi.available;
			lastDpiAvail = dpiAvail;
			var nft = (data && data.nft) || { active: false, rules: {}, app_sets: {}, app_ip_total: 0 };
			var activeAppRules = 0;
			uci.sections('airoha_qos', 'app_rule', function(sec) {
				if (sec.enabled !== '0')
					activeAppRules++;
			});

			oafSaveBtn.disabled = !canWrite || !dpiAvail;
			oafResetBtn.disabled = !canWrite || !dpiAvail;
			oafNoDpiNote.style.display = dpiMissing ? '' : 'none';
			if (dpiFormWrap)
				dpiFormWrap.style.display = dpiAvail ? '' : 'none';

			var appSetSummary = [];
			Object.keys(nft.app_sets || {}).sort().reverse().forEach(function(k) {
				var v = nft.app_sets[k];
				appSetSummary.push(_('Q%s: %d v4 / %d v6').format(k.slice(1), v.v4 || 0, v.v6 || 0));
			});

			var applyAllBtn = L.hasViewPermission() ? E('button', {
				type: 'button',
				class: 'btn cbi-button cbi-button-apply aq-btn-sm',
				click: function() {
					applyAllBtn.disabled = true;
					qos.callApplyCatalogRules('all_defaults', 'category', '', -1).then(function(res) {
						applyAllBtn.disabled = false;
						if (!res || !res.ok) {
							ui.addNotification(null, E('p', {}, [_('Failed to apply catalog: %s').format((res && res.error) || String(res ? res.code : 'unknown'))]), 'error');
							return;
						}
						ui.addNotification(null, E('p', {}, [
							_('Applied %d catalog categories (%d apps) to kernel DPI & dnsmasq/nftables. Reloading…').format(res.count || 0, res.total_apps || catIndex.appCount)
						]), 'info');
						window.setTimeout(function() { window.location.reload(); }, 450);
					}).catch(function(err) {
						applyAllBtn.disabled = false;
						ui.addNotification(null, E('p', {}, [_('Failed to apply catalog: %s').format(err && err.message ? err.message : String(err))]), 'error');
					});
				}
			}, [_('Apply Full Catalog')]) : null;

			var catCard = qos.card(
				_('App Signature Catalog'),
				activeAppRules > 0
					? qos.badge(catIndex.custom ? _('%d rules · Custom').format(activeAppRules) : _('%d rules · Built-in').format(activeAppRules), 'good')
					: qos.badge(catIndex.custom ? _('Custom Catalog · Not Applied') : _('Not Applied'), catIndex.custom ? 'warn' : ''),
				[
					E('div', { class: 'aq-kpi' }, [
						_('%d apps · %d domains').format(catIndex.appCount || 302, catIndex.domainTotal || 0)
					]),
					E('p', { class: 'aq-note' }, [
						dpiAvail
							? (appSetSummary.length
								? _('Dual-Engine Active (TLS SNI + DNS nftset + %d ports) · %s').format(catIndex.portTotal || 0, appSetSummary.join(' · '))
								: (catIndex.custom
									? _('Custom app signature catalog (%d apps · %d ports). Applying rules feeds both kernel TLS SNI DPI (DoH-proof) and dnsmasq nftset.').format(catIndex.appCount || 302, catIndex.portTotal || 0)
									: _('Curated ZTE-compatible catalog (%d apps · %d ports). Applying rules feeds both kernel TLS SNI DPI (DoH-proof) and dnsmasq nftset.').format(catIndex.appCount || 302, catIndex.portTotal || 0)))
							: (appSetSummary.length
								? _('Hardware-Only Mode: DNS nftset + %d port rules · %s').format(catIndex.portTotal || 0, appSetSummary.join(' · '))
								: _('Hardware-Only Mode: applying rules feeds dnsmasq nftset and nftables port rules (%d apps · %d ports). Install kmod-airoha-dpi to add first-packet TLS/QUIC SNI and OAF DPI.').format(catIndex.appCount || 302, catIndex.portTotal || 0))
					]),
					E('div', { class: 'aq-actions-row' }, [
						E('button', {
							type: 'button',
							class: 'btn cbi-button cbi-button-action aq-btn-sm',
							click: function() {
								openCatalogManager('manage', function() { window.location.reload(); });
							}
						}, [_('Catalog (%d)').format(catIndex.appCount || 302)]),
						L.hasViewPermission() ? E('button', {
							type: 'button',
							class: 'btn cbi-button aq-btn-sm',
							click: function() {
								openCatalogManager('import', function() { window.location.reload(); });
							}
						}, [_('Batch Import')]) : null,
						applyAllBtn
					])
				]
			);

			var dpiTone = !dpiKnown ? '' : (!dpiAvail ? 'warn' : (dpi.enabled ? 'good' : 'warn'));
			var dpiText = !dpiKnown ? _('Standby') : (!dpiAvail ? _('Hardware Only (No DPI)') : (dpi.enabled ? (nft.dpi_gate ? _('Active · Delay Gate') : _('Active · Passive')) : _('Paused')));
			var dpiCard = qos.card(_('First-Packet DPI & Tracked IPs'), qos.badge(dpiText, dpiTone), [
				E('div', { class: 'aq-kpi' }, [
					dpiAvail
						? _('%d DPI rules · %d tracked IPs').format((dpi.dom_rules || 0) + (dpi.sig_rules || 0), nft.app_ip_total || 0)
						: _('%d tracked IPs').format(nft.app_ip_total || 0)
				]),
				E('p', { class: 'aq-note' }, [
					dpiAvail
						? _('SNI %d · QUIC %d · HTTP %d · OAF %d · Anti-BT %d · Active nft: %d').format(
							dpi.sni_hits || 0, dpi.quic_hits || 0, dpi.http_hits || 0, dpi.oaf_hits || 0, dpi.bt_hits || 0,
							Object.keys(nft.rules || {}).length)
						: _('Hardware QoS mode active: PPE2/QDMA 8-VoQ queues, dnsmasq nftset, Port Shaper, and Netfilter DoS run at wire speed with zero DPI overhead.')
				]),
				E('div', { class: 'aq-actions-row' }, [
					dpiAvail ? E('a', { href: L.url('admin/network/airoha_qos/applimit'), class: 'btn cbi-button cbi-button-action aq-btn-sm' }, [_('App & Domain Limits ↗')]) : null,
					dpiAvail ? E('a', { href: L.url('admin/network/airoha_qos/audit'), class: 'btn cbi-button aq-btn-sm' }, [_('Hardware Audit ↗')]) : null,
					E('a', { href: L.url('admin/network/airoha_qos/conntrack'), class: 'btn cbi-button aq-btn-sm' }, [_('Inspect Live Connections ↗')]),
					E('a', { href: L.url('admin/network/airoha_qos/cockpit'), class: 'btn cbi-button aq-btn-sm' }, [_('Scenario Presets ↗')])
				])
			]);

			dom.content(statusMount, [
				E('div', { class: 'aq-grid' }, [catCard, dpiCard]),
				renderActiveRulesTable(data, catIndex, oafMeta, hints)
			]);
		}

		dom.content(liveMount, [statusMount, oafCard]);

		/* UCI Form */
		var m = new form.Map('airoha_qos');

		/* Section 1: Kernel DPI & Dynamic Protection */
		var sDpi = m.section(form.NamedSection, 'dpi', 'dpi', _('First-Packet L7 DPI & Dynamic Protection Engine'));
		sDpi.addremove = false;
		sDpi.anonymous = false;

		var o = sDpi.option(form.Flag, 'enabled', _('Enable Kernel First-Packet DPI'),
			_('Inspects initial packets of new connections for TLS SNI, HTTP Host, OAF byte signatures, and BitTorrent/WebRTC/UDP P2P, then hands steady-state traffic to PPE2 hardware (0% CPU).'));
		o.default = '1'; o.rmempty = false;

		o = sDpi.option(form.Flag, 'delay_offload', _('Delay Hardware Flow Offload Until Classified'),
			_('Gates fw4 flow add @ft on upper ct->mark bit 0x80000000 so TLS ClientHello & initial L7 handshakes finish before ASIC offload. Preserves lower 24 bits for policy routing and Multi-WAN marks.'));
		o.default = '1'; o.rmempty = false;

		o = sDpi.option(form.Value, 'dpi_max_pkts', _('Initial Inspection Window (Packets)'));
		o.datatype = 'range(2,256)'; o.default = '16';

		o = sDpi.option(form.Flag, 'anti_bt', _('Strict BT / WebRTC / UDP P2P Auto-Demotion'),
			_('Detects BitTorrent/DHT/uTP, WebRTC DataChannel P2P (exempts SRTP voice/video), and multi-peer bulk UDP P2P swarms, demoting them to the BT/P2P queue and Group #25 cap.'));
		o.default = '1'; o.rmempty = false;

		o = sDpi.option(form.ListValue, 'bt_cos', _('BT / P2P Target Queue'));
		for (var c = 0; c <= 7; c++) o.value(String(c), 'Q' + c);
		o.default = '0';

		o = sDpi.option(form.Flag, 'elephant_enabled', _('Elephant Flow Auto-Demotion'),
			_('Automatically demotes unclassified bulk transfers exceeding the MiB threshold while exempting allowlisted/console hosts and interactive small flows.'));
		o.default = '1'; o.rmempty = false;

		o = sDpi.option(form.Value, 'elephant_mb', _('Elephant Threshold (MiB)'));
		o.datatype = 'range(1,512)'; o.default = '2';

		o = sDpi.option(form.ListValue, 'elephant_cos', _('Elephant Flow Target Queue'));
		for (var c2 = 0; c2 <= 7; c2++) o.value(String(c2), 'Q' + c2);
		o.default = '1';

		o = sDpi.option(form.Flag, 'pps_guard_enabled', _('Game Queue PPS Guard'),
			_('Demotes misclassified UDP floods in Q6/Q7 that exceed the packet-rate limit so gaming jitter stays flat.'));
		o.default = '1'; o.rmempty = false;

		o = sDpi.option(form.Value, 'pps_guard_pps', _('PPS Guard Threshold (pkt/s)'));
		o.datatype = 'range(50,50000)'; o.default = '450';

		o = sDpi.option(form.Value, 'exempt_ips', _('Exempt IPs / CIDRs (space-separated)'),
			_('Hosts exempt from Elephant Flow & PPS Guard demotion (e.g. 192.168.2.88 192.168.2.99/32).'));
		o.optional = true;

		/* Section 2: Global Fast-Path Smart Protections */
		var sGlb = m.section(form.NamedSection, 'global', 'global', _('Fast-Path Smart Protections (nftables + ASIC)'));
		sGlb.addremove = false;
		sGlb.anonymous = false;

		o = sGlb.option(form.Flag, 'enabled', _('Master Smart SQM Enable'));
		o.default = '1'; o.rmempty = false;

		o = sGlb.option(form.Flag, 'pure_ack_boost', _('Pure TCP ACK Acceleration'),
			_('Prioritizes pure TCP ACK packets (<=80 bytes) into high-priority VoQ to prevent download stalls under uplink saturation.'));
		o.default = '1'; o.rmempty = false;

		o = sGlb.option(form.ListValue, 'pure_ack_cos', _('Pure ACK Queue'));
		for (var ca = 0; ca <= 7; ca++) o.value(String(ca), 'Q' + ca);
		o.default = '6';

		o = sGlb.option(form.Flag, 'web_jhash', _('Web Multi-Queue Hash Balancing (Q4 / Q3 / Q2)'),
			_('Spreads unclassified HTTP/HTTPS flows across Q4, Q3, and Q2 via 4-tuple jhash so one heavy web transfer never blocks other browser tabs.'));
		o.default = '1'; o.rmempty = false;

		o = sGlb.option(form.Flag, 'dscp_scrub_wan', _('Global WAN DSCP Scrubbing'),
			_('Resets untrusted inbound ISP DSCP markings to CS0 (0) before local classification rules run.'));
		o.default = '0'; o.rmempty = false;

		o = sGlb.option(form.Flag, 'small_pkt_prio', _('Small Interactive Packet Priority'));
		o.default = '1'; o.rmempty = false;

		o = sGlb.option(form.Value, 'small_pkt_bytes', _('Small Packet Max Bytes'));
		o.datatype = 'range(64,1024)'; o.default = '256';

		o = sGlb.option(form.ListValue, 'default_cos', _('Default Baseline Queue (Unclassified Flows)'));
		for (var cd = 0; cd <= 7; cd++) o.value(String(cd), 'Q' + cd);
		o.default = '2';

		/* Section 3: Console Game One-Click Boost */
		var sCon = m.section(form.GridSection, 'console_game', _('Console & Gaming Host Boost (UDP ≠ 80,443)'));
		sCon.addremove = true;
		sCon.anonymous = true;
		o = sCon.option(form.Flag, 'enabled', _('Enabled')); o.default = '1'; o.editable = true;
		o = sCon.option(form.Value, 'name', _('Device Name')); o.placeholder = 'PS5 / Switch / Gaming PC';
		o = sCon.option(form.Value, 'ip', _('IPv4 / IPv6 (or suffix mask)')); o.placeholder = '192.168.2.88 or ::1234/::ffff:ffff:ffff:ffff';
		o = sCon.option(form.Value, 'mac', _('MAC (optional)'));
		Object.keys(hints).forEach(function(k) { if (k !== '_byIp') o.value(k, hints[k].label); });
		o = sCon.option(form.Value, 'exclude_ports', _('Exclude UDP Ports')); o.default = '!=80,443';
		o = sCon.option(form.ListValue, 'cos', _('Queue'));
		for (var cg = 7; cg >= 0; cg--) o.value(String(cg), 'Q' + cg);
		o.default = '6';

		/* Section 4: App Category / App Rules (Catalog + SNI + dnsmasq nftset) */
		var sApp = m.section(form.GridSection, 'app_rule',
			_('App Signature Rules (%d)').format(catIndex.appCount || 302),
			_('Match by category or single app via kernel TLS SNI DPI, dnsmasq nftset, and ports (per-app overrides category).'));
		sApp.addremove = true;
		sApp.anonymous = true;
		sApp.sortable = true;
		sApp.nodescriptions = true;
		o = sApp.option(form.Flag, 'enabled', _('Enabled')); o.default = '1'; o.rmempty = false; o.editable = true;
		o = sApp.option(form.ListValue, 'match_type', _('Scope'));
		o.value('category', _('App Category')); o.value('app', _('Single App')); o.default = 'category'; o.rmempty = false;
		o = sApp.option(form.ListValue, 'category', _('Category'));
		o.default = 'mobile_game';
		(catalog.categories || []).forEach(function(cat) {
			o.value(cat.id, _('%s (%d · Q%d)').format(cat.name ? _(cat.name) : cat.id, cat.count || 0, cat.default_cos != null ? cat.default_cos : 5));
		});
		o.depends('match_type', 'category');
		o = sApp.option(form.Value, 'app_id', _('Application'));
		o.depends('match_type', 'app');
		o.rmempty = false;
		o.textvalue = function(section_id) {
			var val = this.cfgvalue(section_id);
			if (!val) return '—';
			var a = appById[val];
			if (!a) return val;
			var cname = catLabelById[a.cat] || a.cat || '';
			return _('[%s] %s (%d domains / %d ports)').format(cname, a._dispName || a.id, a.d_cnt || 0, (a.t_cnt || 0) + (a.u_cnt || 0));
		};
		o.renderWidget = function(section_id, option_index, cfgvalue) {
			var curVal = cfgvalue != null ? String(cfgvalue) : '';
			var hiddenEl = new ui.Hiddenfield(curVal, { id: this.cbid(section_id) });
			var hiddenNode = hiddenEl.render();
			var selectedEl = E('div', { class: 'aq-note', style: 'margin:0 0 6px;font-weight:600' });
			var listEl = E('div', {
				style: 'max-height:220px;overflow-y:auto;border:1px solid var(--aq-border, rgba(148,163,184,.28));border-radius:6px;margin-top:6px;padding:4px'
			});
			var query = '';
			var composing = false;
			var timer = null;

			function formatAppLabel(a) {
				var cname = catLabelById[a.cat] || a.cat || '';
				return _('[%s] %s (%d domains / %d ports)').format(cname, a._dispName || a.id, a.d_cnt || 0, (a.t_cnt || 0) + (a.u_cnt || 0));
			}

			function updateSelected() {
				var a = curVal ? appById[curVal] : null;
				selectedEl.textContent = a ? formatAppLabel(a) : (curVal || '—');
			}

			function pickApp(id) {
				curVal = id;
				hiddenEl.setValue(id);
				updateSelected();
				renderMatches();
				hiddenNode.dispatchEvent(new CustomEvent('widget-change', { bubbles: true }));
			}

			function renderMatches() {
				var ql = query.trim().toLowerCase();
				var matched = [];
				for (var i = 0; i < catalogApps.length; i++) {
					var a = catalogApps[i];
					if (!ql || a._search.indexOf(ql) >= 0)
						matched.push(a);
				}
				var shown = matched.slice(0, 80);
				if (curVal && appById[curVal] && !shown.some(function(x) { return x.id === curVal; }))
					shown.unshift(appById[curVal]);
				var rows = shown.map(function(a) {
					var active = (a.id === curVal);
					var cname = catLabelById[a.cat] || a.cat || '';
					return E('div', {
						class: 'aq-applim-pick-row' + (active ? ' is-sel' : ''),
						style: 'cursor:pointer',
						click: function() { pickApp(a.id); }
					}, [
						E('span', { class: 'aq-applim-pick-name' }, [a._dispName || a.id]),
						E('span', { class: 'aq-applim-pick-meta' }, [
							_('%s · %d domains / %d ports').format(cname, a.d_cnt || 0, (a.t_cnt || 0) + (a.u_cnt || 0))
						])
					]);
				});
				if (!rows.length)
					rows.push(E('div', { class: 'aq-applim-pick-empty' }, [_('No matching applications found.')]));
				else if (matched.length > 80)
					rows.push(E('div', { class: 'aq-applim-pick-empty' }, [_('Showing first 80 of %d matches — type to narrow down.').format(matched.length)]));
				dom.content(listEl, rows);
			}

			var searchInp = E('input', {
				type: 'search',
				class: 'cbi-input-text',
				placeholder: _('Search %d apps by name, ID, or category…').format(catalogApps.length),
				compositionstart: function() { composing = true; },
				compositionend: function(ev) { composing = false; query = ev.target.value; renderMatches(); },
				input: function(ev) {
					if (composing) return;
					query = ev.target.value;
					if (timer) window.clearTimeout(timer);
					timer = window.setTimeout(function() { timer = null; renderMatches(); }, 110);
				}
			});

			updateSelected();
			renderMatches();
			return E('div', { style: 'min-width:260px' }, [hiddenNode, selectedEl, searchInp, listEl]);
		};
		o = sApp.option(form.ListValue, 'cos', _('Target Queue'));
		for (var cc = 7; cc >= 0; cc--) o.value(String(cc), COS_LABELS[String(cc)]);
		o.default = '6'; o.rmempty = false;
		o = sApp.option(form.Value, 'dscp_set', _('Rewrite DSCP'));
		o.modalonly = true; o.placeholder = _('Keep unchanged'); o.rmempty = true;
		[
			['ef', _('ef (46 · Voice / Gaming)')],
			['cs6', _('cs6 (48 · Control)')],
			['cs5', _('cs5 (40 · Real-time Video)')],
			['af41', _('af41 (34 · Video Meeting)')],
			['cs1', _('cs1 (8 · Background)')],
			['cs0', _('cs0 (0 · Clear / Default)')]
		].forEach(function(pair) { o.value(pair[0], pair[1]); });

		/* Section 5: Custom Classify Rules (IPv6 Suffix Mask & ≠ Port Exclusion) */
		var sCls = m.section(form.GridSection, 'classify', _('Custom Classification Rules (Supports IPv6 Suffix Mask & ≠ Port Exclusion)'));
		sCls.addremove = true;
		sCls.anonymous = true;
		sCls.sortable = true;
		o = sCls.option(form.Flag, 'enabled', _('Enabled')); o.default = '1'; o.editable = true;
		o = sCls.option(form.Value, 'name', _('Rule Name')); o.placeholder = 'My Rule';
		o = sCls.option(form.ListValue, 'proto', _('Proto'));
		o.value('any', 'Any'); o.value('tcp', 'TCP'); o.value('udp', 'UDP'); o.value('tcp_udp', 'TCP+UDP'); o.value('icmp', 'ICMP');
		o.default = 'any';
		o = sCls.option(form.Value, 'src_ip', _('Source IP / Suffix Mask'));
		o.placeholder = '192.168.2.50 or ::1234/::ffff:ffff:ffff:ffff'; o.optional = true;
		o = sCls.option(form.Value, 'dst_port', _('Dst Port (supports ≠)'));
		o.placeholder = '3074,27015-27050 or !=80,443'; o.optional = true;
		o = sCls.option(form.ListValue, 'cos', _('Queue'));
		for (var cr = 7; cr >= 0; cr--) o.value(String(cr), 'Q' + cr);
		o.default = '6';
		o = sCls.option(form.Flag, 'exempt', _('Exempt Bulk')); o.default = '0';

		renderTopLive(null);

		return m.render().then(function(formNode) {
			dpiFormWrap = formNode.querySelector('#cbi-airoha_qos-dpi');
			if (dpiFormWrap)
				dpiFormWrap.style.display = lastDpiAvail ? '' : 'none';
			return qos.setupLivePage(
				_('DPI Engine, App Catalog & Classification Rules'),
				_('Manage & apply the %d-app signature catalog (TLS SNI + dnsmasq nftset + ports), live OpenAppFilter byte-offset rules, dynamic anti-bufferbloat protections, and custom IPv6-suffix rules.').format(catIndex.appCount || 302),
				liveMount,
				function(next) { renderTopLive(next); refreshNpuBadge(); },
				formNode,
				{
					interval: 8,
					statusScope: 'rules',
					extraControls: [
						function() { return npuBadgeMount; }
					]
				}
			);
		});
	}
});
