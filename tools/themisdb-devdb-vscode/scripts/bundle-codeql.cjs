const { copyFileSync, mkdirSync } = require("node:fs");
const { join } = require("node:path");

const source = join(__dirname, "..", "..", "themisdb-devdb-mcp");
const target = join(__dirname, "..", "dist", "codeql");
mkdirSync(target, { recursive: true });
for (const name of ["codeql_sarif_mcp.py", "inspect_codeql_sarif.py", "strict_json.py"]) {
  copyFileSync(join(source, name), join(target, name));
}
