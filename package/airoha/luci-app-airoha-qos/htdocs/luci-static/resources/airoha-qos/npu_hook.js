// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require baseclass';
'require dom';
'require rpc';

var callNpuOverview = rpc.declare({
	object: 'luci.airoha-npu',
	method: 'overview',
	expect: { '': {} },
	reject: false
});

var ROLE_LABELS = {
	0: 'Off',
	1: 'Supervisor',
	2: 'Wi-Fi RX (WFO)',
	3: 'Wi-Fi TX (WFO)',
	4: 'xPON DBA',
	5: 'Tunnel Encap',
	6: 'IPTV M2U',
	7: 'SQM Uplink',
	8: 'TR-471 Speedtest',
	9: 'DPI & Audit',
	10: 'SQM Downlink',
	11: 'Tunnel Decap'
};

var ROLE_ALIAS = {
	off: 0,
	supervisor: 1,
	direct_rx: 2,
	wfo_rx: 2,
	wfo_tx: 3,
	dba: 4,
	tunnel: 5,
	tunnel_encap: 5,
	encap: 5,
	ipsec: 5,
	srv6: 5,
	mcast: 6,
	m2u: 6,
	fq_codel: 7,
	sqm: 7,
	sqm_ul: 7,
	tr471: 8,
	dpi: 9,
	audit: 9,
	dpi_audit: 9,
	sqm_dl: 10,
	tunnel_decap: 11,
	decap: 11
};

function badge(text, tone) {
	return E('span', { class: 'aq-badge' + (tone ? ' aq-' + tone : '') }, text);
}

function roleLabel(id) {
	return ROLE_LABELS[id] ? _(ROLE_LABELS[id]) : _('Unknown');
}

function resolveWantedRoles(featureIds) {
	var wantedRoles = {};
	var wantedList = [];
	var roleOrder = {};
	(featureIds || []).forEach(function(fid) {
		var rid = ROLE_ALIAS[fid];
		if (rid != null && !wantedRoles[rid]) {
			wantedRoles[rid] = true;
			roleOrder[rid] = wantedList.length;
			wantedList.push(rid);
		}
	});
	return { map: wantedRoles, list: wantedList, order: roleOrder };
}

function matchOrderedHarts(harts, wanted) {
	var matched = (harts || []).filter(function(h) { return !!wanted.map[h.role]; });
	matched.sort(function(a, b) {
		var oa = wanted.order[a.role] != null ? wanted.order[a.role] : 999;
		var ob = wanted.order[b.role] != null ? wanted.order[b.role] : 999;
		return (oa !== ob) ? (oa - ob) : ((a.hart || 0) - (b.hart || 0));
	});
	return matched;
}

return baseclass.extend({
	mount: function(container, featureIds, title, showSummary) {
		var wanted = resolveWantedRoles(featureIds);

		function refresh() {
			return callNpuOverview().then(function(st) {
				if (!st || !st.has_npu || !st.harts || !st.harts.ok) {
					dom.content(container, []);
					return;
				}
				var caps = (st.caps && st.caps.ok && st.caps.data) || {};
				var harts = st.harts.data || [];
				var matched = matchOrderedHarts(harts, wanted);
				var assigned = harts.filter(function(h) { return h.role && h.role !== 0; });
				var onlineAssigned = assigned.filter(function(h) { return !!h.online; });

				var statusBadge;
				var summaryText;
				if (matched.length) {
					var anyFault = matched.some(function(h) { return (h.faults || 0) > 0; });
					var anyOnline = matched.some(function(h) { return !!h.online; });
					statusBadge = anyFault
						? badge(_('Fault'), 'danger')
						: badge(anyOnline ? _('Assigned · Online') : _('Assigned · Standby'), anyOnline ? 'good' : 'warn');
					summaryText = matched.map(function(h) {
						return roleLabel(h.role) + ' · Hart ' + h.hart;
					}).join(' + ');
				} else {
					var roleNames = wanted.list.map(roleLabel).join(' / ');
					statusBadge = badge(_('Not Assigned'), '');
					summaryText = roleNames
						? _('No hart assigned to %s.').format(roleNames)
						: _('No matching OpenNPU role assigned.');
				}

				var extraText = null;
				if (showSummary) {
					var activeList = assigned.map(function(h) {
						return 'Hart ' + h.hart + ' (' + roleLabel(h.role) + ')';
					}).join(' · ');
					extraText = E('div', { class: 'aq-note', style: 'margin:4px 0 0' }, [
						_('OpenNPU %s · %d / %d harts assigned (%d online)').format(
							caps.chip || 'AN7581', assigned.length, caps.harts || harts.length, onlineAssigned.length
						) + (activeList ? (' · ' + activeList) : '')
					]);
				}

				dom.content(container, [
					E('div', { class: 'aq-card' }, [
						E('div', {
							class: 'aq-card-head',
							style: 'flex-wrap:wrap;gap:10px;border-bottom:none;padding-bottom:14px'
						}, [
							E('div', { style: 'min-width:0;flex:1 1 280px' }, [
								E('div', { style: 'display:flex;align-items:center;gap:8px;flex-wrap:wrap' }, [
									E('h3', { class: 'aq-title', style: 'margin:0' }, [title || _('OpenNPU Coprocessor')]),
									statusBadge
								]),
								E('div', { class: 'aq-note', style: 'margin:4px 0 0;color:var(--aq-text-2)' }, [summaryText]),
								extraText
							]),
							E('a', {
								href: L.url('admin/network/airoha_accel/npu'),
								class: 'btn cbi-button aq-btn-sm'
							}, [_('Configure OpenNPU ↗')])
						])
					])
				]);
			}).catch(function() {
				dom.content(container, []);
			});
		}

		refresh();
		return refresh;
	},

	mountBadge: function(container, featureIds, shortLabel) {
		var wanted = resolveWantedRoles(featureIds);

		function refresh() {
			return callNpuOverview().then(function(st) {
				if (!st || !st.has_npu || !st.harts || !st.harts.ok) {
					dom.content(container, []);
					return;
				}
				var harts = st.harts.data || [];
				var matched = matchOrderedHarts(harts, wanted);
				var prefix = shortLabel || _('OpenNPU');
				var tone = '';
				var text;
				var tip;
				if (matched.length) {
					var anyFault = matched.some(function(h) { return (h.faults || 0) > 0; });
					var anyOnline = matched.some(function(h) { return !!h.online; });
					tone = anyFault ? ' aq-danger' : (anyOnline ? ' aq-good' : ' aq-warn');
					var ids = matched.map(function(h) { return 'Hart ' + h.hart; }).join(' / ');
					text = prefix + ' · ' + ids + ' ↗';
					tip = matched.map(function(h) {
						return roleLabel(h.role) + ' · Hart ' + h.hart;
					}).join(' + ') + ' — ' + _('Configure OpenNPU ↗');
				} else {
					text = prefix + ' · ' + _('Not Assigned') + ' ↗';
					tip = _('Configure OpenNPU ↗');
				}
				dom.content(container, [
					E('a', {
						href: L.url('admin/network/airoha_accel/npu'),
						class: 'aq-badge' + tone,
						style: 'text-decoration:none;cursor:pointer',
						title: tip
					}, [text])
				]);
			}).catch(function() {
				dom.content(container, []);
			});
		}

		refresh();
		return refresh;
	}
});
