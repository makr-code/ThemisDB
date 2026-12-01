const fs = require("node:fs");
const path = require("node:path");
const esbuild = require("esbuild");

const root = path.resolve(__dirname, "..");
const runtimePolicy = fs.readFileSync(path.resolve(root, "..", "..", "cmake", "packaging", "WindowsRuntimePolicy.cmake"), "utf8");
const policyBlock = /set\(THEMIS_WINDOWS_OS_DLLS\s+([^)]*)\)/.exec(runtimePolicy);
const windowsOsDlls = policyBlock?.[1].trim().split(/\s+/);
if (!windowsOsDlls?.length || windowsOsDlls.some(name => !/^[a-z0-9._-]+\.dll$/.test(name))) {
  throw new Error("Cannot read the canonical Windows OS DLL packaging policy.");
}
const result = esbuild.buildSync({
  absWorkingDir: root,
  entryPoints: ["src/backendArchive.ts"],
  bundle: true,
  platform: "node",
  target: "node20",
  outfile: "dist/backendArchive.js",
  metafile: true,
  define: { __THEMIS_WINDOWS_OS_DLLS__: JSON.stringify(windowsOsDlls) },
  logLevel: "warning"
});
const packages = new Set();
for (const input of Object.keys(result.metafile.inputs)) {
  const parts = input.split(/[\\/]/);
  const index = parts.lastIndexOf("node_modules");
  if (index < 0) continue;
  const end = index + (parts[index + 1].startsWith("@") ? 3 : 2);
  packages.add(path.resolve(root, ...parts.slice(0, end)));
}
const notices = ["Third-party licenses for the bundled backend archive reader.\n"];
for (const directory of [...packages].sort()) {
  const manifest = JSON.parse(fs.readFileSync(path.join(directory, "package.json"), "utf8"));
  const license = fs.readdirSync(directory).find(name => /^licen[sc]e(?:\..*)?$/i.test(name));
  if (!license) throw new Error(`Missing redistribution license for ${manifest.name}`);
  notices.push(`\n--- ${manifest.name} ${manifest.version} ---\n\n${fs.readFileSync(path.join(directory, license), "utf8")}`);
}
fs.writeFileSync(path.join(root, "dist/backendArchive.LICENSE.txt"), notices.join("\n"));
