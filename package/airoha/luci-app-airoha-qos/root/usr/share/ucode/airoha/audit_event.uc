// SPDX-License-Identifier: GPL-2.0-only
'use strict';

// The kernel exports the same 16 columns to LuCI, USB and the UDP reader.
// Keep the row decoder independent of the large hardware and policy libraries.
export function parse_audit_line(s) {
	let f = split(s, '\t');
	if (length(f) < 16)
		return null;
	return {
		seq: +f[0],
		ts: +f[1],
		family: +f[2],
		proto: +f[3],
		src: f[4],
		sport: +f[5],
		dst: f[6],
		dport: +f[7],
		mac: f[8] == '-' ? '' : lc(f[8]),
		cos: +f[9],
		source: f[10],
		audit_grp: +f[11],
		app_id: f[12] == '-' ? '' : f[12],
		app_name: f[13] == '-' ? '' : f[13],
		host: f[14] == '-' ? '' : f[14],
		bytes: +f[15]
	};
};
