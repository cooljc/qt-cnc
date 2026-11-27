#!/usr/bin/env bash
# Regenerates src/grblstrings.cpp from OpenBuilds-CONTROL's grblStrings.js.
# Usage: tools/gen_grblstrings.sh [path/to/OpenBuilds-CONTROL]
set -euo pipefail
here="$(cd "$(dirname "$0")/.." && pwd)"
src="$(cd "${1:-$here/../OpenBuilds-CONTROL}" && pwd)"

node -e '
const g = require(process.argv[1] + "/grblStrings.js");
const esc = s => JSON.stringify(s);
const table = (name, fn) => {
  let s = `static const QHash<int, QString> &${name}()\n{\n    static const QHash<int, QString> t = {\n`;
  for (let i = 0; i < 300; i++) if (fn(i)) s += `        {${i}, QStringLiteral(${esc(fn(i))})},\n`;
  return s + "    };\n    return t;\n}\n";
};
let out = "// Generated from OpenBuilds-CONTROL grblStrings.js by tools/gen_grblstrings.sh - do not edit by hand.\n";
out += "#include \"grblstrings.h\"\n#include <QHash>\n\nnamespace GrblStrings {\n\n";
out += table("errorTable", g.errors) + "\n" + table("alarmTable", g.alarms) + "\n";
out += "QString error(int code)\n{\n    return errorTable().value(code, QStringLiteral(\"Unknown error\"));\n}\n\n";
out += "QString alarm(int code)\n{\n    return alarmTable().value(code, QStringLiteral(\"Unknown alarm\"));\n}\n\n} // namespace GrblStrings\n";
process.stdout.write(out);
' "$src" > "$here/src/grblstrings.cpp"
echo "Wrote $here/src/grblstrings.cpp"
