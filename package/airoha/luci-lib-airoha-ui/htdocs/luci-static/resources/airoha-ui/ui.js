// SPDX-License-Identifier: GPL-2.0-only
// Airoha Shared LuCI Design System — monochrome SVG icons, refined SVG charts,
// and structured layout primitives following the De-AI UI specification.
'use strict';
'require baseclass';

var SVG_NS = 'http://www.w3.org/2000/svg';
var CSS_VER = '20261222b';
var cssLoaded = false;
var svgIdSeq = 0;

/* Monochrome 24x24 linear icon paths (stroke-width 1.5, zero emojis). */
var ICONS = {
	activity:     ['M22 12h-4l-3 9L9 3l-3 9H2'],
	alert:        ['M10.29 3.86L1.82 18a2 2 0 0 0 1.71 3h16.94a2 2 0 0 0 1.71-3L13.71 3.86a2 2 0 0 0-3.42 0z', 'M12 9v4', 'M12 17h.01'],
	'arrow-up-right': ['M7 17L17 7', 'M7 7h10v10'],
	chart:        ['M3 3v18h18', 'M7 16l4-4 4 3 5-6'],
	check:        ['M20 6L9 17l-5-5'],
	'chevron-right': ['M9 18l6-6-6-6'],
	clock:        ['M12 2a10 10 0 1 0 0 20 10 10 0 0 0 0-20z', 'M12 6v6l4 2'],
	cpu:          ['M4 4h16v16H4z', 'M9 9h6v6H9z', 'M9 1v3', 'M15 1v3', 'M9 20v3', 'M15 20v3', 'M20 9h3', 'M20 14h3', 'M1 9h3', 'M1 14h3'],
	download:     ['M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4', 'M7 10l5 5 5-5', 'M12 15V3'],
	edit:         ['M11 4H4a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h14a2 2 0 0 0 2-2v-7', 'M18.5 2.5a2.12 2.12 0 0 1 3 3L12 15l-4 1 1-4 9.5-9.5z'],
	eye:          ['M1 12s4-8 11-8 11 8 11 8-4 8-11 8-11-8-11-8z', 'M12 9a3 3 0 1 0 0 6 3 3 0 0 0 0-6z'],
	filter:       ['M22 3H2l8 9.46V19l4 2v-8.54L22 3z'],
	globe:        ['M12 2a10 10 0 1 0 0 20 10 10 0 0 0 0-20z', 'M2 12h20', 'M12 2a15.3 15.3 0 0 1 4 10 15.3 15.3 0 0 1-4 10 15.3 15.3 0 0 1-4-10 15.3 15.3 0 0 1 4-10z'],
	layers:       ['M12 2L2 7l10 5 10-5-10-5z', 'M2 17l10 5 10-5', 'M2 12l10 5 10-5'],
	lock:         ['M5 11h14v10H5z', 'M7 11V7a5 5 0 0 1 10 0v4'],
	network:      ['M9 3h6v6H9z', 'M2 15h6v6H2z', 'M16 15h6v6h-6z', 'M12 9v3', 'M5 15v-3h14v3'],
	play:         ['M5 3l14 9-14 9V3z'],
	plus:         ['M12 5v14', 'M5 12h14'],
	power:        ['M18.36 6.64a9 9 0 1 1-12.73 0', 'M12 2v10'],
	radio:        ['M12 12m-2 0a2 2 0 1 0 4 0a2 2 0 1 0-4 0', 'M16.24 7.76a6 6 0 0 1 0 8.49', 'M7.76 16.24a6 6 0 0 1 0-8.49', 'M19.07 4.93a10 10 0 0 1 0 14.14', 'M4.93 19.07a10 10 0 0 1 0-14.14'],
	refresh:      ['M23 4v6h-6', 'M1 20v-6h6', 'M3.51 9a9 9 0 0 1 14.85-3.36L23 10', 'M1 14l4.64 4.36A9 9 0 0 0 20.49 15'],
	server:       ['M2 3h20v7H2z', 'M2 14h20v7H2z', 'M6 6.5h.01', 'M6 17.5h.01'],
	shield:       ['M12 22s8-4 8-10V5l-8-3-8 3v7c0 6 8 10 8 10z'],
	sliders:      ['M4 21v-7', 'M4 10V3', 'M12 21v-9', 'M12 8V3', 'M20 21v-5', 'M20 12V3', 'M1 14h6', 'M9 8h6', 'M17 16h6'],
	terminal:     ['M4 17l6-6-6-6', 'M12 19h8'],
	thermometer:  ['M14 14.76V3.5a2.5 2.5 0 0 0-5 0v11.26a4.5 4.5 0 1 0 5 0z'],
	trash:        ['M3 6h18', 'M19 6v14a2 2 0 0 1-2 2H7a2 2 0 0 1-2-2V6', 'M8 6V4a2 2 0 0 1 2-2h4a2 2 0 0 1 2 2v2'],
	tv:           ['M2 7h20v14H2z', 'M17 2l-5 5-5-5'],
	upload:       ['M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4', 'M17 8l-5-5-5 5', 'M12 3v12'],
	wifi:         ['M5 12.55a11 11 0 0 1 14.08 0', 'M1.42 9a16 16 0 0 1 21.16 0', 'M8.53 16.11a6 6 0 0 1 6.95 0', 'M12 20h.01'],
	zap:          ['M13 2L3 14h9l-1 8 10-12h-9l1-8z']
};

function svgEl(tag, attrs, children) {
	var el = document.createElementNS(SVG_NS, tag);
	if (attrs) {
		Object.keys(attrs).forEach(function (k) {
			if (attrs[k] != null)
				el.setAttribute(k, String(attrs[k]));
		});
	}
	if (Array.isArray(children)) {
		children.forEach(function (c) {
			if (c) el.appendChild(c);
		});
	}
	return el;
}

function loadCss() {
	if (cssLoaded || typeof document === 'undefined')
		return;
	var href = ((typeof L !== 'undefined' && L.resource)
		? L.resource('airoha-ui/design.css')
		: '/luci-static/resources/airoha-ui/design.css') + '?v=' + CSS_VER;
	var existing = document.querySelector('link[data-airoha-ui="design"]');
	if (!existing) {
		var link = document.createElement('link');
		link.rel = 'stylesheet';
		link.href = href;
		link.setAttribute('data-airoha-ui', 'design');
		document.head.appendChild(link);
	} else if (existing.getAttribute('href') !== href) {
		existing.setAttribute('href', href);
	}
	cssLoaded = true;
}

function cacheGet(key, maxAgeMs) {
	if (!key || typeof window === 'undefined' || !window.sessionStorage)
		return null;
	try {
		var raw = window.sessionStorage.getItem(key);
		if (!raw) return null;
		var obj = JSON.parse(raw);
		if (!obj || typeof obj !== 'object' || obj.d == null)
			return null;
		if (maxAgeMs && (Date.now() - (obj.ts || 0)) > maxAgeMs)
			return null;
		return obj.d;
	} catch (e) {
		return null;
	}
}

function cacheSet(key, data) {
	if (!key || data == null || typeof window === 'undefined' || !window.sessionStorage)
		return;
	try {
		window.sessionStorage.setItem(key, JSON.stringify({ ts: Date.now(), d: data }));
	} catch (e) {}
}

function onVisible(fn) {
	if (typeof document === 'undefined' || typeof fn !== 'function')
		return;
	document.addEventListener('visibilitychange', function () {
		if (!document.hidden)
			fn();
	});
}

function icon(name, size, extraClass) {
	var paths = ICONS[name] || ICONS.activity;
	var sz = size || 16;
	var svg = svgEl('svg', {
		width: sz,
		height: sz,
		viewBox: '0 0 24 24',
		fill: 'none',
		stroke: 'currentColor',
		'stroke-width': '1.5',
		'stroke-linecap': 'round',
		'stroke-linejoin': 'round',
		'aria-hidden': 'true',
		'class': extraClass ? ('ah-ico ' + extraClass) : 'ah-ico'
	});
	paths.forEach(function (d) {
		svg.appendChild(svgEl('path', { d: d }));
	});
	return svg;
}

function dot(tone) {
	return E('span', {
		'class': tone ? ('ah-dot ah-dot-' + tone) : 'ah-dot',
		'aria-hidden': 'true'
	});
}

function pill(text, tone, opts) {
	opts = opts || {};
	var cls = 'ah-pill' + (tone ? (' ah-pill-' + tone) : '');
	var kids = [];
	if (opts.dot !== false)
		kids.push(dot(tone));
	else if (opts.icon)
		kids.push(icon(opts.icon, 13));
	kids.push(document.createTextNode(String(text == null ? '' : text)));
	return E('span', { 'class': cls }, kids);
}

function button(label, opts) {
	opts = opts || {};
	var cls = 'ah-btn';
	if (opts.kind && opts.kind !== 'secondary')
		cls += ' ah-btn-' + opts.kind;
	if (opts.small)
		cls += ' ah-btn-sm';
	if (opts.className)
		cls += ' ' + opts.className;

	var attrs = {
		type: opts.type || 'button',
		'class': cls
	};
	if (opts.disabled) attrs.disabled = 'disabled';
	if (opts.title) attrs.title = opts.title;
	if (opts.onClick) attrs.click = opts.onClick;

	var kids = [];
	if (opts.icon) kids.push(icon(opts.icon, opts.small ? 13 : 15));
	if (label != null && label !== '') kids.push(document.createTextNode(String(label)));
	return E('button', attrs, kids);
}

function page(children, extraClass) {
	loadCss();
	var cls = extraClass ? ('ah-page ' + extraClass) : 'ah-page';
	return E('div', { 'class': cls }, Array.isArray(children) ? children : [children]);
}

function header(title, opts) {
	opts = opts || {};
	var leftKids = [];
	if (opts.icon)
		leftKids.push(E('div', { 'class': 'ah-header-icon' }, [icon(opts.icon, 18)]));
	var titleKids = [E('h2', { 'class': 'ah-title' }, [String(title || '')])];
	if (opts.subtitle)
		titleKids.push(E('p', { 'class': 'ah-subtitle' }, [String(opts.subtitle)]));
	leftKids.push(E('div', { 'class': 'ah-stack', style: 'gap:0' }, titleKids));

	var rightKids = [];
	if (Array.isArray(opts.badges))
		opts.badges.forEach(function (b) { if (b) rightKids.push(b); });
	if (Array.isArray(opts.actions))
		opts.actions.forEach(function (a) { if (a) rightKids.push(a); });

	return E('div', { 'class': 'ah-header' }, [
		E('div', { 'class': 'ah-header-main' }, leftKids),
		rightKids.length ? E('div', { 'class': 'ah-header-meta' }, rightKids) : ''
	]);
}

function card(title, body, opts) {
	opts = opts || {};
	var cls = 'ah-card' + (opts.compact ? ' ah-card-compact' : '') + (opts.className ? (' ' + opts.className) : '');
	var kids = [];

	if (title || opts.badge || opts.actions) {
		var left = [];
		if (opts.icon)
			left.push(E('span', { 'class': 'ah-card-icon' }, [icon(opts.icon, 16)]));
		var titleBlock = [E('h3', { 'class': 'ah-card-title' }, [String(title || '')])];
		if (opts.subtitle)
			titleBlock.push(E('div', { 'class': 'ah-card-sub' }, [String(opts.subtitle)]));
		left.push(E('div', {}, titleBlock));

		var right = [];
		if (opts.badge) right.push(opts.badge);
		if (Array.isArray(opts.actions))
			opts.actions.forEach(function (a) { if (a) right.push(a); });

		kids.push(E('div', { 'class': 'ah-card-head' }, [
			E('div', { 'class': 'ah-card-title-wrap' }, left),
			right.length ? E('div', { 'class': 'ah-actions' }, right) : ''
		]));
	}

	if (Array.isArray(body)) {
		body.forEach(function (b) { if (b != null && b !== '') kids.push(b); });
	} else if (body != null && body !== '') {
		kids.push(body);
	}

	var attrs = { 'class': cls };
	if (opts.id) attrs.id = opts.id;
	return E('section', attrs, kids);
}

/* Smooth cubic Bezier SVG sparkline with non-scaling strokes and crisp circular focus dot. */
function sparkline(values, opts) {
	opts = opts || {};
	var pts = Array.isArray(values) ? values.filter(function (v) { return isFinite(Number(v)); }).map(Number) : [];
	if (pts.length < 2) pts = [0, 0];
	var w = 1000;
	var h = Math.max(16, Number(opts.height) || 44);
	var padY = Math.min(6, Math.max(4, Math.round(h * 0.12)));
	var minV = opts.min != null ? opts.min : Math.min.apply(null, pts);
	var maxV = opts.max != null ? opts.max : Math.max.apply(null, pts);
	if (maxV <= minV) maxV = minV + 1;

	var coords = pts.map(function (v, idx) {
		var x = (idx / (pts.length - 1)) * w;
		var y = padY + (1 - (v - minV) / (maxV - minV)) * (h - padY * 2);
		return [x, y];
	});

	var pathD = 'M' + coords[0][0].toFixed(1) + ',' + coords[0][1].toFixed(1);
	for (var i = 0; i < coords.length - 1; i++) {
		var p0 = coords[Math.max(0, i - 1)];
		var p1 = coords[i];
		var p2 = coords[i + 1];
		var p3 = coords[Math.min(coords.length - 1, i + 2)];
		var cp1x = p1[0] + (p2[0] - p0[0]) / 6;
		var cp1y = Math.max(padY, Math.min(h - padY, p1[1] + (p2[1] - p0[1]) / 6));
		var cp2x = p2[0] - (p3[0] - p1[0]) / 6;
		var cp2y = Math.max(padY, Math.min(h - padY, p2[1] - (p3[1] - p1[1]) / 6));
		pathD += ' C' + cp1x.toFixed(1) + ',' + cp1y.toFixed(1) + ' ' +
			cp2x.toFixed(1) + ',' + cp2y.toFixed(1) + ' ' +
			p2[0].toFixed(1) + ',' + p2[1].toFixed(1);
	}

	var areaD = pathD + ' L' + coords[coords.length - 1][0].toFixed(1) + ',' + (h - 1) +
		' L' + coords[0][0].toFixed(1) + ',' + (h - 1) + ' Z';
	var last = coords[coords.length - 1];
	var lastXPct = ((last[0] / w) * 100).toFixed(3) + '%';
	var lastYPct = ((last[1] / h) * 100).toFixed(3) + '%';
	var padYPct = ((padY / h) * 100).toFixed(2) + '%';
	var gradId = 'ah-grad-' + (++svgIdSeq);
	var strokeColor = opts.color || 'var(--ah-accent)';

	var defs = svgEl('defs', {}, [
		svgEl('linearGradient', { id: gradId, x1: '0', y1: '0', x2: '0', y2: '1' }, [
			svgEl('stop', { offset: '0%', 'stop-color': strokeColor, 'stop-opacity': '0.18' }),
			svgEl('stop', { offset: '100%', 'stop-color': strokeColor, 'stop-opacity': '0' })
		])
	]);

	var svg = svgEl('svg', {
		'class': 'ah-sparkline',
		viewBox: '0 0 ' + w + ' ' + h,
		preserveAspectRatio: 'none',
		'aria-hidden': 'true'
	}, [
		defs,
		svgEl('path', { d: areaD, fill: 'url(#' + gradId + ')' }),
		svgEl('path', {
			d: pathD,
			fill: 'none',
			stroke: strokeColor,
			'stroke-width': '1.75',
			'stroke-linecap': 'round',
			'stroke-linejoin': 'round',
			'vector-effect': 'non-scaling-stroke'
		})
	]);

	return E('div', {
		'class': 'ah-sparkline-wrap',
		style: 'height:' + h + 'px',
		'aria-hidden': 'true'
	}, [
		E('div', { 'class': 'ah-sparkline-stage' }, [
			svg,
			E('span', {
				'class': 'ah-sparkline-guide',
				style: 'left:' + lastXPct + ';top:' + padYPct + ';border-left-color:' + strokeColor
			}),
			E('span', {
				'class': 'ah-sparkline-dot',
				style: 'left:' + lastXPct + ';top:' + lastYPct + ';border-color:' + strokeColor
			})
		])
	]);
}

/* Capacity / progress bar with true 45-degree diagonal hatch on remaining track. */
function capacityBar(used, total, opts) {
	opts = opts || {};
	var u = Math.max(0, Number(used) || 0);
	var t = Math.max(1, Number(total) || 1);
	var pct = Math.max(0, Math.min(100, (u / t) * 100));
	var fillTone = opts.tone ? ('var(--ah-' + opts.tone + ')') : 'var(--ah-accent-fill)';

	var bar = E('div', {
		'class': 'ah-bar-track',
		role: 'progressbar',
		'aria-valuemin': '0',
		'aria-valuemax': '100',
		'aria-valuenow': pct.toFixed(1)
	}, pct > 0 ? [
		E('div', {
			'class': 'ah-bar-fill',
			style: 'width:' + pct.toFixed(2) + '%;background:' + fillTone
		})
	] : []);

	if (!opts.label && !opts.rightText)
		return bar;

	return E('div', { 'class': 'ah-bar-wrap' }, [
		E('div', { 'class': 'ah-bar-meta' }, [
			E('span', {}, [String(opts.label || '')]),
			E('span', { 'class': 'ah-num' }, [String(opts.rightText || (pct.toFixed(1) + '%'))])
		]),
		bar
	]);
}

/* Segmented stacked bar with true 45-degree hatch remainder. */
function stackedBar(segments, total, opts) {
	opts = opts || {};
	var t = Math.max(1, Number(total) || 1);
	var usedPct = 0;
	var segEls = [];

	(segments || []).forEach(function (seg) {
		var val = Math.max(0, Number(seg.value) || 0);
		if (!val) return;
		var segPct = Math.min(100 - usedPct, (val / t) * 100);
		if (segPct <= 0) return;
		var color = seg.color || (seg.tone ? ('var(--ah-' + seg.tone + ')') : 'var(--ah-accent-fill)');
		var style = 'width:' + segPct.toFixed(2) + '%;background:' + color;
		if (seg.opacity != null)
			style += ';opacity:' + String(seg.opacity);
		segEls.push(E('div', { 'class': 'ah-bar-seg', style: style }));
		usedPct += segPct;
	});

	var bar = E('div', {
		'class': 'ah-bar-track ah-bar-stacked',
		'aria-hidden': 'true'
	}, segEls);

	if (!opts.legend)
		return bar;

	var legendItems = (segments || []).map(function (seg) {
		return E('span', { 'class': 'ah-row', style: 'gap:6px;font-size:12px;color:var(--ah-text-2)' }, [
			E('span', {
				'class': 'ah-dot',
				style: 'background:' + (seg.color || (seg.tone ? ('var(--ah-' + seg.tone + ')') : 'var(--ah-accent-fill)'))
			}),
			E('span', {}, [String(seg.label || '')]),
			seg.text != null ? E('span', { 'class': 'ah-num', style: 'color:var(--ah-text);font-weight:500' }, [String(seg.text)]) : ''
		]);
	});

	return E('div', { 'class': 'ah-bar-wrap' }, [
		bar,
		E('div', { 'class': 'ah-row', style: 'gap:16px' }, legendItems)
	]);
}

function kpiCard(opts) {
	opts = opts || {};
	var valNode = E('div', { 'class': 'ah-kpi-val-row' }, [
		E('span', { 'class': 'ah-kpi-val' }, [String(opts.value != null ? opts.value : '-')]),
		opts.unit ? E('span', { 'class': 'ah-kpi-unit' }, [String(opts.unit)]) : ''
	]);

	var topRight = opts.badge || (opts.icon ? E('span', { 'class': 'ah-card-icon' }, [icon(opts.icon, 15)]) : '');
	var kids = [
		E('div', { 'class': 'ah-kpi-top' }, [
			E('span', { 'class': 'ah-kpi-label' }, [String(opts.label || '')]),
			topRight
		]),
		valNode
	];

	if (opts.bar) kids.push(opts.bar);
	if (opts.sparkline) kids.push(opts.sparkline);
	if (opts.sub || opts.delta) {
		kids.push(E('div', { 'class': 'ah-kpi-sub' }, [
			E('span', {}, [String(opts.sub || '')]),
			opts.delta ? E('span', { 'class': 'ah-num' }, [String(opts.delta)]) : ''
		]));
	}
	return E('div', { 'class': 'ah-kpi' }, kids);
}

function kpiGrid(cards, cols) {
	var cls = 'ah-grid ' + (cols === 2 ? 'ah-grid-2' : cols === 3 ? 'ah-grid-3' : 'ah-grid-4');
	return E('div', { 'class': cls }, cards || []);
}

function kvList(rows) {
	return E('div', { 'class': 'ah-kv' }, (rows || []).map(function (r) {
		return E('div', { 'class': 'ah-kv-row' }, [
			E('span', { 'class': 'ah-kv-key' }, [String(r[0])]),
			E('span', { 'class': 'ah-kv-val' + (r[2] ? (' ' + r[2]) : '') }, [
				typeof r[1] === 'object' && r[1] !== null ? r[1] : String(r[1] != null ? r[1] : '-')
			])
		]);
	}));
}

function table(columns, rows, opts) {
	opts = opts || {};
	if (!rows || !rows.length) {
		return E('div', { 'class': 'ah-empty' }, [String(opts.emptyText || '-')]);
	}
	var thead = E('thead', {}, [
		E('tr', {}, columns.map(function (c) {
			return E('th', { 'class': c.numeric ? 'ah-num' : '' }, [String(c.label || '')]);
		}))
	]);
	var tbody = E('tbody', {}, rows.map(function (r) {
		return E('tr', {}, columns.map(function (c, idx) {
			var cell = Array.isArray(r) ? r[idx] : r[c.key];
			var cls = (c.numeric ? 'ah-num' : '') + (c.mono ? ' ah-mono' : '');
			return E('td', { 'class': cls.trim() }, [
				typeof cell === 'object' && cell !== null ? cell : String(cell != null ? cell : '-')
			]);
		}));
	}));
	return E('div', { 'class': 'ah-table-wrap' }, [
		E('table', { 'class': 'ah-table' }, [thead, tbody])
	]);
}

function notice(text, tone, opts) {
	opts = opts || {};
	var cls = 'ah-notice' + (tone ? (' ah-notice-' + tone) : '');
	var ic = opts.icon || (tone === 'err' ? 'alert' : tone === 'warn' ? 'alert' : tone === 'ok' ? 'check' : 'activity');
	return E('div', { 'class': cls }, [
		E('span', { style: 'display:inline-flex;margin-top:2px;flex-shrink:0' }, [icon(ic, 15)]),
		E('div', {}, [typeof text === 'object' && text !== null ? text : String(text || '')])
	]);
}

function field(label, control, help) {
	return E('div', { 'class': 'ah-field' }, [
		E('label', { 'class': 'ah-field-label' }, [String(label || '')]),
		control,
		help ? E('div', { 'class': 'ah-field-help' }, [String(help)]) : ''
	]);
}

function tabBar(tabs, activeId, onChange) {
	return E('div', { 'class': 'ah-tabs', role: 'tablist' }, (tabs || []).map(function (t) {
		var active = t.id === activeId;
		return E('button', {
			type: 'button',
			role: 'tab',
			'aria-selected': active ? 'true' : 'false',
			'class': active ? 'ah-tab is-active' : 'ah-tab',
			click: function () { if (onChange) onChange(t.id); }
		}, [
			t.icon ? icon(t.icon, 14) : '',
			document.createTextNode(String(t.label || t.id))
		]);
	}));
}

function fmtBytes(n) {
	var v = Number(n);
	if (!isFinite(v) || v < 0) return '-';
	var units = ['B', 'KB', 'MB', 'GB', 'TB'];
	var i = 0;
	while (v >= 1024 && i < units.length - 1) { v /= 1024; i++; }
	return (i === 0 ? v.toFixed(0) : v.toFixed(1)) + ' ' + units[i];
}

function fmtKbps(k) {
	var v = Number(k);
	if (!isFinite(v) || v < 0) return '-';
	if (v >= 1000000) return (v / 1000000).toFixed(2) + ' Gbps';
	if (v >= 1000) return (v / 1000).toFixed(1) + ' Mbps';
	return v.toFixed(0) + ' Kbps';
}

function fmtBps(bps) {
	var v = Number(bps);
	if (!isFinite(v) || v < 0) return '-';
	if (v >= 1000000000) return (v / 1000000000).toFixed(2) + ' Gbps';
	if (v >= 1000000) return (v / 1000000).toFixed(1) + ' Mbps';
	if (v >= 1000) return (v / 1000).toFixed(0) + ' Kbps';
	return v.toFixed(0) + ' bps';
}

function fmtNum(n) {
	var v = Number(n);
	if (!isFinite(v)) return '-';
	return v.toLocaleString();
}

function fmtDbm(v) {
	var n = Number(v);
	if (v == null || v === '' || !isFinite(n)) return '-';
	return n.toFixed(2) + ' dBm';
}

/* Accessible pill toggle switch. */
function toggleSwitch(checked, onChange, opts) {
	opts = opts || {};
	var isOn = !!checked;
	var disabled = !!opts.disabled;
	var node = E('button', {
		type: 'button',
		role: 'switch',
		'aria-checked': isOn ? 'true' : 'false',
		disabled: disabled ? 'disabled' : null,
		'class': 'ah-switch' + (isOn ? ' is-on' : '') + (disabled ? ' is-disabled' : ''),
		style: 'border:0;background:transparent;padding:0;font-family:inherit;color:var(--ah-text);font-size:13px;',
		click: function () {
			if (disabled) return;
			isOn = !isOn;
			node.setAttribute('aria-checked', isOn ? 'true' : 'false');
			node.classList.toggle('is-on', isOn);
			if (onChange) onChange(isOn, node);
		}
	}, [
		E('span', { 'class': 'ah-switch-track' }, [
			E('span', { 'class': 'ah-switch-thumb' })
		]),
		opts.label ? E('span', {}, [String(opts.label)]) : ''
	]);
	return node;
}

/* Collapsible fold card with sessionStorage persistence. */
function fold(title, key, body, opts) {
	opts = opts || {};
	var storeKey = key ? ('ah_fold_' + key) : null;
	var open = opts.defaultOpen === true;
	if (storeKey && typeof sessionStorage !== 'undefined') {
		var saved = sessionStorage.getItem(storeKey);
		if (saved === '1') open = true;
		else if (saved === '0') open = false;
	}
	var headLeft = E('span', { 'class': 'ah-row', style: 'gap:8px' }, [
		opts.icon ? E('span', { 'class': 'ah-card-icon' }, [icon(opts.icon, 15)]) : '',
		E('span', {}, [String(title || '')]),
		opts.badge || ''
	]);
	var det = E('details', {
		'class': 'ah-fold',
		open: open ? 'open' : null,
		toggle: function () {
			if (storeKey && typeof sessionStorage !== 'undefined')
				sessionStorage.setItem(storeKey, det.open ? '1' : '0');
		}
	}, [
		E('summary', { 'class': 'ah-fold-head' }, [
			headLeft,
			E('span', { 'class': 'ah-fold-chev' }, [icon('chevron-right', 15)])
		]),
		E('div', { 'class': 'ah-fold-body' }, Array.isArray(body) ? body : [body])
	]);
	return det;
}

/* Clickable compact preset pills (e.g. 10M / 50M / 100M / 500M / Unlimited). */
function presetPills(presets, currentVal, onSelect) {
	var cur = String(currentVal == null ? '' : currentVal);
	return E('div', { 'class': 'ah-presets' }, (presets || []).map(function (p) {
		var val = String(p.value);
		return E('button', {
			type: 'button',
			'class': 'ah-preset-btn' + (cur === val ? ' is-active' : ''),
			click: function () { if (onSelect) onSelect(p.value, p); }
		}, [String(p.label || p.value)]);
	}));
}

/* 8-Queue hardware telemetry bar row (Q7..Q0). */
function queueBar(qIdx, name, pct, rightText, opts) {
	opts = opts || {};
	var p = Math.max(0, Math.min(100, Number(pct) || 0));
	var hi = qIdx >= 6;
	return E('div', { 'class': 'ah-q-row' }, [
		E('span', { 'class': 'ah-q-tag' + (hi ? ' is-hi' : '') }, ['Q' + qIdx]),
		E('span', { style: 'font-weight:500;color:var(--ah-text);white-space:nowrap;overflow:hidden;text-overflow:ellipsis' }, [String(name || ('Queue ' + qIdx))]),
		capacityBar(p, 100, { tone: opts.tone || (hi ? 'accent' : '') }),
		E('span', { 'class': 'ah-num', style: 'text-align:right;font-size:12px;color:var(--ah-text-2)' }, [String(rightText || (p.toFixed(0) + '%'))])
	]);
}

/* Clean interactive topology pipeline diagram. */
function topologyFlow(nodes) {
	var kids = [];
	(nodes || []).forEach(function (n, idx) {
		if (idx > 0)
			kids.push(E('div', { 'class': 'ah-topo-arrow' }, [icon('chevron-right', 16)]));
		kids.push(E('div', { 'class': 'ah-topo-node' + (n.active ? ' is-active' : '') }, [
			E('div', { 'class': 'ah-between', style: 'gap:6px' }, [
				E('span', { style: 'font-size:12px;font-weight:600;color:var(--ah-text)' }, [String(n.title || '')]),
				n.tone ? dot(n.tone) : ''
			]),
			n.value ? E('div', { 'class': 'ah-mono ah-num', style: 'font-size:12px;color:var(--ah-accent);font-weight:500' }, [String(n.value)]) : '',
			n.sub ? E('div', { style: 'font-size:11px;color:var(--ah-text-3)' }, [String(n.sub)]) : ''
		]));
	});
	return E('div', { 'class': 'ah-topo' }, kids);
}

/* Physical port strip (lan1..lan4 + pon0). */
function portStrip(ports) {
	return E('div', { 'class': 'ah-port-strip' }, (ports || []).map(function (p) {
		var up = !!p.up;
		return E('div', { 'class': 'ah-port-tile' + (up ? ' is-up' : '') }, [
			E('div', { 'class': 'ah-between' }, [
				E('span', { 'class': 'ah-mono', style: 'font-weight:600;font-size:13px' }, [String(p.name || '')]),
				pill(up ? (p.speed || 'UP') : (p.downLabel || 'Down'), up ? 'ok' : 'neutral')
			]),
			p.sub ? E('div', { 'class': 'ah-num', style: 'font-size:12px;color:var(--ah-text-3)' }, [String(p.sub)]) : ''
		]);
	}));
}

/* Dual-series smooth Bezier SVG chart with non-scaling guides & circular focus dots. */
function dualChart(seriesA, seriesB, opts) {
	opts = opts || {};
	var a = Array.isArray(seriesA) ? seriesA.map(Number).filter(isFinite) : [];
	var b = Array.isArray(seriesB) ? seriesB.map(Number).filter(isFinite) : [];
	if (a.length < 2) a = [0, 0];
	if (b.length < 2) b = [0, 0];
	var w = 1000;
	var h = Math.max(60, Number(opts.height) || 140);
	var padL = 0, padR = 0, padT = 12, padB = 12;
	var all = a.concat(b);
	var minV = opts.min != null ? opts.min : 0;
	var maxV = opts.max != null ? opts.max : Math.max.apply(null, all);
	if (maxV <= minV) maxV = minV + 1;

	function toPath(arr) {
		var cs = arr.map(function (v, i) {
			var x = padL + (i / (arr.length - 1)) * (w - padL - padR);
			var y = padT + (1 - (v - minV) / (maxV - minV)) * (h - padT - padB);
			return [x, y];
		});
		var d = 'M' + cs[0][0].toFixed(1) + ',' + cs[0][1].toFixed(1);
		for (var i = 0; i < cs.length - 1; i++) {
			var p0 = cs[Math.max(0, i - 1)], p1 = cs[i], p2 = cs[i + 1], p3 = cs[Math.min(cs.length - 1, i + 2)];
			var c1x = p1[0] + (p2[0] - p0[0]) / 6;
			var c1y = Math.max(padT, Math.min(h - padB, p1[1] + (p2[1] - p0[1]) / 6));
			var c2x = p2[0] - (p3[0] - p1[0]) / 6;
			var c2y = Math.max(padT, Math.min(h - padB, p2[1] - (p3[1] - p1[1]) / 6));
			d += ' C' + c1x.toFixed(1) + ',' + c1y.toFixed(1) + ' ' + c2x.toFixed(1) + ',' + c2y.toFixed(1) + ' ' + p2[0].toFixed(1) + ',' + p2[1].toFixed(1);
		}
		var area = d + ' L' + cs[cs.length - 1][0].toFixed(1) + ',' + (h - padB) + ' L' + cs[0][0].toFixed(1) + ',' + (h - padB) + ' Z';
		return { d: d, area: area, last: cs[cs.length - 1] };
	}

	var pA = toPath(a);
	var pB = toPath(b);
	var gidA = 'ah-dg-' + (++svgIdSeq);
	var colA = opts.colorA || 'var(--ah-accent)';
	var colB = opts.colorB || 'var(--ah-ok)';
	var guides = [0.25, 0.5, 0.75].map(function (f) {
		var y = (padT + f * (h - padT - padB)).toFixed(1);
		return svgEl('line', {
			x1: padL, y1: y, x2: w - padR, y2: y,
			stroke: 'var(--ah-text-3)', 'stroke-width': '1', 'stroke-opacity': '0.12',
			'stroke-dasharray': '3 3', 'vector-effect': 'non-scaling-stroke'
		});
	});

	var svg = svgEl('svg', { 'class': 'ah-chart-svg', viewBox: '0 0 ' + w + ' ' + h, preserveAspectRatio: 'none', 'aria-hidden': 'true' }, [
		svgEl('defs', {}, [
			svgEl('linearGradient', { id: gidA, x1: '0', y1: '0', x2: '0', y2: '1' }, [
				svgEl('stop', { offset: '0%', 'stop-color': colA, 'stop-opacity': '0.16' }),
				svgEl('stop', { offset: '100%', 'stop-color': colA, 'stop-opacity': '0' })
			])
		])
	].concat(guides, [
		svgEl('path', { d: pA.area, fill: 'url(#' + gidA + ')' }),
		svgEl('path', { d: pA.d, fill: 'none', stroke: colA, 'stroke-width': '1.75', 'stroke-linecap': 'round', 'stroke-linejoin': 'round', 'vector-effect': 'non-scaling-stroke' }),
		svgEl('path', { d: pB.d, fill: 'none', stroke: colB, 'stroke-width': '1.5', 'stroke-dasharray': '4 3', 'stroke-linecap': 'round', 'stroke-linejoin': 'round', 'vector-effect': 'non-scaling-stroke' })
	]));

	var chartBox = E('div', {
		'class': 'ah-chart-wrap',
		style: 'height:' + h + 'px',
		'aria-hidden': 'true'
	}, [
		E('div', { 'class': 'ah-sparkline-stage' }, [
			svg,
			E('span', {
				'class': 'ah-sparkline-dot',
				style: 'left:' + ((pA.last[0] / w) * 100).toFixed(3) + '%;top:' + ((pA.last[1] / h) * 100).toFixed(3) + '%;border-color:' + colA
			}),
			E('span', {
				'class': 'ah-sparkline-dot ah-sparkline-dot-sm',
				style: 'left:' + ((pB.last[0] / w) * 100).toFixed(3) + '%;top:' + ((pB.last[1] / h) * 100).toFixed(3) + '%;border-color:' + colB
			})
		])
	]);

	if (!opts.labelA && !opts.labelB) return chartBox;
	return E('div', { 'class': 'ah-stack', style: 'gap:8px' }, [
		chartBox,
		E('div', { 'class': 'ah-between', style: 'font-size:12px;color:var(--ah-text-2)' }, [
			E('div', { 'class': 'ah-row', style: 'gap:16px' }, [
				opts.labelA ? E('span', { 'class': 'ah-row', style: 'gap:6px' }, [E('span', { 'class': 'ah-dot', style: 'background:' + colA }), E('span', {}, [String(opts.labelA)])]) : '',
				opts.labelB ? E('span', { 'class': 'ah-row', style: 'gap:6px' }, [E('span', { 'class': 'ah-dot', style: 'background:' + colB }), E('span', {}, [String(opts.labelB)])]) : ''
			]),
			opts.rightText ? E('span', { 'class': 'ah-num' }, [String(opts.rightText)]) : ''
		])
	]);
}

return baseclass.extend({
	loadCss: loadCss,
	cacheGet: cacheGet,
	cacheSet: cacheSet,
	onVisible: onVisible,
	icon: icon,
	dot: dot,
	pill: pill,
	button: button,
	page: page,
	header: header,
	card: card,
	sparkline: sparkline,
	capacityBar: capacityBar,
	stackedBar: stackedBar,
	dualChart: dualChart,
	kpiCard: kpiCard,
	kpiGrid: kpiGrid,
	kvList: kvList,
	table: table,
	notice: notice,
	field: field,
	tabBar: tabBar,
	toggleSwitch: toggleSwitch,
	fold: fold,
	presetPills: presetPills,
	queueBar: queueBar,
	topologyFlow: topologyFlow,
	portStrip: portStrip,
	fmtBytes: fmtBytes,
	fmtKbps: fmtKbps,
	fmtBps: fmtBps,
	fmtNum: fmtNum,
	fmtDbm: fmtDbm
});
