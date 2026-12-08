#!/bin/sh
# The polkit rule of the system updates (updates/org.tilewin.updates-auto.rules),
# run with node in a stand-in of polkit: for an administrator at the computer it
# lets tilewin-updates-auto and "tilewin-updates-root clean" run without the
# password, and nothing else: not installing by hand, not the weekly clean-up,
# not clean with more words, not for others, not from afar.
#
# usage: updates_rules.sh <rules file>
set -u
if ! command -v node >/dev/null 2>&1; then
	echo "node is not installed: skipping"
	exit 77
fi
node - "$1" <<'EOJ'
const fs = require("fs");
let rule;
const polkit = { Result: { YES: "yes", NOT_HANDLED: "not handled" },
	addRule: f => { rule = f; } };
new Function("polkit", fs.readFileSync(process.argv[2], "utf8"))(polkit);
const action = (id, line) => ({ id, lookup: k => k === "command_line" ? line : undefined });
const who = (groups, local = true, active = true) =>
	({ isInGroup: g => groups.includes(g), local, active });
const helper = "/usr/local/libexec/tilewin-updates-root";
const manage = "org.tilewin.updates.manage";
const cases = [
	["clean, wheel", action(manage, helper + " clean"), who(["wheel"]), "yes"],
	["clean, sudo", action(manage, helper + " clean"), who(["sudo"]), "yes"],
	["installing by hand", action(manage, helper + " upgrade"), who(["wheel"]), "not handled"],
	["the weekly clean-up", action(manage, helper + " weekly on"), who(["wheel"]), "not handled"],
	["clean with more words", action(manage, helper + " clean x"), who(["wheel"]), "not handled"],
	["clean, not an administrator", action(manage, helper + " clean"), who([]), "not handled"],
	["clean, from afar", action(manage, helper + " clean"), who(["wheel"], false), "not handled"],
	["clean, an inactive session", action(manage, helper + " clean"), who(["wheel"], true, false), "not handled"],
	["installing by themselves", action("org.tilewin.updates.auto", ""), who(["wheel"]), "yes"],
	["another action", action("org.freedesktop.policykit.exec", "/tmp/tilewin-updates-root clean"), who(["wheel"]), "not handled"],
];
let failed = 0;
for (const [what, a, s, want] of cases) {
	const got = rule(a, s);
	if (got !== want) {
		console.log(`FAIL: ${what}: ${got}, not ${want}`);
		failed++;
	}
}
console.log(failed ? `${failed} failed` : "all passed");
process.exit(failed ? 1 : 0);
EOJ
