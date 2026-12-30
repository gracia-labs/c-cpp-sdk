import { existsSync, mkdirSync, rmSync } from "node:fs";
import { join } from "node:path";

// Clean Release build of the Windows examples: bun scripts/build-windows.js.
if (process.platform !== "win32") {
  console.error("build-windows.js runs on Windows only.");
  process.exit(1);
}

const ZIP = "windows.zip";
const FILES = ["gracia_sdk.dll", "desktop_viewer.exe", "xr_viewer.exe"];
const root = join(import.meta.dir, "..");
const buildDir = join(root, "build", "prebuilt-windows");
const outDir = join(root, "prebuilt");
const outZip = join(outDir, ZIP);
const tar = join(process.env.SystemRoot || "C:\\Windows", "System32", "tar.exe");

function run(cmd, args, cwd = root) {
  const r = Bun.spawnSync([cmd, ...args], { cwd, stdout: "inherit", stderr: "inherit" });
  if (r.exitCode !== 0) process.exit(r.exitCode ?? 1);
}

rmSync(buildDir, { recursive: true, force: true });
mkdirSync(outDir, { recursive: true });
rmSync(outZip, { force: true });

try {
  run("cmake", ["-S", root, "-B", buildDir, "-DCMAKE_BUILD_TYPE=Release"]);
  run("cmake", ["--build", buildDir, "--config", "Release", "--target", "desktop_viewer", "xr_viewer", "--parallel"]);

  const releaseBin = join(buildDir, "bin", "Release");
  const binDir = existsSync(join(releaseBin, "desktop_viewer.exe")) ? releaseBin : join(buildDir, "bin");
  run(tar, ["-cf", outZip, "--format=zip", ...FILES], binDir);
} finally {
  rmSync(buildDir, { recursive: true, force: true });
}

console.log(`Wrote ${outZip}`);
