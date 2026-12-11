// Builds, signs, installs and launches examples/android_viewer on Android:
//   bun scripts/run-android.js [--build-only] FILE_OR_URL... [OPTIONS...]
import { createHash, createPrivateKey, createPublicKey, generateKeyPairSync, sign } from "node:crypto";
import { existsSync, mkdirSync, readdirSync, readFileSync, statSync, writeFileSync } from "node:fs";
import { homedir } from "node:os";
import { basename, join } from "node:path";
import { createInterface } from "node:readline/promises";
import { deflateRawSync } from "node:zlib";

const ROOT = join(import.meta.dir, "..");
const BUILD = join(ROOT, "build", "android");
const WORK = join(BUILD, "apk");
const APP_ID = "com.gracia.android_viewer";
const DEVICE_FILES = `/sdcard/Android/data/${APP_ID}/files`;
const WIN = process.platform === "win32";

const exe = (p) => (WIN && !p.endsWith(".exe") ? `${p}.exe` : p);

function newest(dir) {
  if (!existsSync(dir)) return null;
  const items = readdirSync(dir).sort((a, b) => a.localeCompare(b, undefined, { numeric: true }));
  return items.length ? join(dir, items.at(-1)) : null;
}

function findAndroidSdk() {
  const candidates = [
    process.env.ANDROID_HOME,
    process.env.ANDROID_SDK_ROOT,
    WIN ? join(process.env.LOCALAPPDATA ?? "", "Android", "Sdk")
        : process.platform === "darwin" ? join(homedir(), "Library", "Android", "sdk")
                                        : join(homedir(), "Android", "Sdk"),
  ].filter(Boolean);
  for (const dir of candidates) if (existsSync(dir)) return dir;
  throw new Error("Android SDK not found; set ANDROID_HOME");
}

function findAndroidNdk(sdk) {
  const env = process.env.ANDROID_NDK_HOME ?? process.env.ANDROID_NDK_ROOT;
  if (env && existsSync(env)) return env;
  const fromSdk = newest(join(sdk, "ndk"));
  if (fromSdk) return fromSdk;
  throw new Error("Android NDK not found; install NDK or set ANDROID_NDK_HOME");
}

function findNinja(sdk) {
  const onPath = Bun.which("ninja");
  if (onPath) return onPath;
  const cmakeDir = newest(join(sdk, "cmake"));
  if (cmakeDir) {
    const bundled = exe(join(cmakeDir, "bin", "ninja"));
    if (existsSync(bundled)) return bundled;
  }
  return null;
}

function spawnCmd(cmd, args, { cwd = ROOT, capture = false } = {}) {
  const r = Bun.spawnSync([cmd, ...args], {
    cwd,
    stdout: capture ? "pipe" : "inherit",
    stderr: capture ? "pipe" : "inherit",
  });
  return { code: r.exitCode ?? 1, out: r.stdout ? Buffer.from(r.stdout).toString("utf8") : "" };
}

function runCmd(cmd, args, opts = {}) {
  const r = spawnCmd(cmd, args, opts);
  if (r.code !== 0) {
    if (opts.capture && r.out) process.stderr.write(r.out);
    process.exit(r.code);
  }
  return r.out;
}

// --- Pure JS CRC32 and ZIP entry appender (no external zip binary needed) ---

const CRC_TABLE = new Uint32Array(256);
for (let i = 0; i < 256; i++) {
  let c = i;
  for (let k = 0; k < 8; k++) c = (c & 1) ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
  CRC_TABLE[i] = c >>> 0;
}

function crc32(buf) {
  let c = 0xffffffff;
  for (let i = 0; i < buf.length; i++) c = CRC_TABLE[(c ^ buf[i]) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}

function appendZipEntries(zipBuf, entries) {
  const eocd = zipBuf.lastIndexOf(Buffer.from([0x50, 0x4b, 0x05, 0x06]));
  if (eocd < 0) throw new Error("invalid APK archive: EOCD record not found");
  const cdSize = zipBuf.readUInt32LE(eocd + 12);
  const cdOffset = zipBuf.readUInt32LE(eocd + 16);
  const oldEntries = zipBuf.readUInt16LE(eocd + 10);

  const localParts = [];
  const cdParts = [];
  let cursor = cdOffset;

  for (const { name, data } of entries) {
    const nameBuf = Buffer.from(name, "utf8");
    const crc = crc32(data);
    const deflated = deflateRawSync(data);
    const useDeflate = deflated.length < data.length;
    const payload = useDeflate ? deflated : data;
    const method = useDeflate ? 8 : 0;

    const local = Buffer.alloc(30 + nameBuf.length);
    local.writeUInt32LE(0x04034b50, 0);
    local.writeUInt16LE(20, 4);
    local.writeUInt16LE(method, 8);
    local.writeUInt16LE(0x0021, 12);
    local.writeUInt32LE(crc, 14);
    local.writeUInt32LE(payload.length, 18);
    local.writeUInt32LE(data.length, 22);
    local.writeUInt16LE(nameBuf.length, 26);
    nameBuf.copy(local, 30);
    localParts.push(local, payload);

    const cd = Buffer.alloc(46 + nameBuf.length);
    cd.writeUInt32LE(0x02014b50, 0);
    cd.writeUInt16LE(20, 4);
    cd.writeUInt16LE(20, 6);
    cd.writeUInt16LE(method, 10);
    cd.writeUInt16LE(0x0021, 14);
    cd.writeUInt32LE(crc, 16);
    cd.writeUInt32LE(payload.length, 20);
    cd.writeUInt32LE(data.length, 24);
    cd.writeUInt16LE(nameBuf.length, 28);
    cd.writeUInt32LE(cursor, 42);
    nameBuf.copy(cd, 46);
    cdParts.push(cd);

    cursor += local.length + payload.length;
  }

  const addedLocal = Buffer.concat(localParts);
  const addedCd = Buffer.concat(cdParts);
  const newEocd = Buffer.from(zipBuf.subarray(eocd));
  newEocd.writeUInt16LE(oldEntries + entries.length, 8);
  newEocd.writeUInt16LE(oldEntries + entries.length, 10);
  newEocd.writeUInt32LE(cdSize + addedCd.length, 12);
  newEocd.writeUInt32LE(cdOffset + addedLocal.length, 16);

  return Buffer.concat([
    zipBuf.subarray(0, cdOffset),
    addedLocal,
    zipBuf.subarray(cdOffset, cdOffset + cdSize),
    addedCd,
    newEocd,
  ]);
}

// --- Pure JS self-signed X.509 v3 DER cert and APK Signature Scheme v2 ---

function derLen(n) {
  if (n < 0x80) return Buffer.from([n]);
  const bytes = [];
  for (let v = n; v > 0; v >>= 8) bytes.unshift(v & 0xff);
  return Buffer.from([0x80 | bytes.length, ...bytes]);
}
const derWrap = (tag, body) => Buffer.concat([Buffer.from([tag]), derLen(body.length), body]);
const derSeq = (...parts) => derWrap(0x30, Buffer.concat(parts));
const derSet = (...parts) => derWrap(0x31, Buffer.concat(parts));
const derBitString = (buf) => derWrap(0x03, Buffer.concat([Buffer.from([0x00]), buf]));

function selfSignedCertDer(privateKey, publicKey) {
  // OID 1.2.840.113549.1.1.11 (sha256WithRSAEncryption) + NULL
  const sha256Rsa = derSeq(
    Buffer.from([0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b]),
    Buffer.from([0x05, 0x00]),
  );
  // CN=Gracia Android Viewer Debug (OID 2.5.4.3)
  const name = derSeq(derSet(derSeq(
    Buffer.from([0x06, 0x03, 0x55, 0x04, 0x03]),
    derWrap(0x0c, Buffer.from("Gracia Android Viewer Debug", "utf8")),
  )));
  const validity = derSeq(
    derWrap(0x17, Buffer.from("250101000000Z", "ascii")),
    derWrap(0x17, Buffer.from("491231235959Z", "ascii")),
  );
  const tbs = derSeq(
    derWrap(0xa0, Buffer.from([0x02, 0x01, 0x02])), // v3
    Buffer.from([0x02, 0x01, 0x01]),                 // serialNumber = 1
    sha256Rsa,
    name,
    validity,
    name,
    publicKey.export({ type: "spki", format: "der" }),
  );
  return derSeq(tbs, sha256Rsa, derBitString(sign("sha256", tbs, privateKey)));
}

function debugSigningKey() {
  const keyPath = join(WORK, "debug-key.pem");
  const certPath = join(WORK, "debug-cert.der");
  if (!existsSync(keyPath) || !existsSync(certPath)) {
    const { privateKey, publicKey } = generateKeyPairSync("rsa", { modulusLength: 2048 });
    writeFileSync(keyPath, privateKey.export({ type: "pkcs8", format: "pem" }));
    writeFileSync(certPath, selfSignedCertDer(privateKey, publicKey));
  }
  return [createPrivateKey(readFileSync(keyPath)), readFileSync(certPath)];
}

const u32 = (n) => { const b = Buffer.alloc(4); b.writeUInt32LE(n); return b; };
const u64 = (n) => { const b = Buffer.alloc(8); b.writeBigUInt64LE(BigInt(n)); return b; };
const prefixed = (...parts) => { const body = Buffer.concat(parts); return Buffer.concat([u32(body.length), body]); };
const sequence = (items) => prefixed(...items.map((item) => prefixed(item)));

function apkV2Digest(sections) {
  const chunks = [];
  for (const section of sections) {
    for (let at = 0; at < section.length; at += 1 << 20) {
      const chunk = section.subarray(at, at + (1 << 20));
      chunks.push(createHash("sha256").update(Buffer.from([0xa5])).update(u32(chunk.length)).update(chunk).digest());
    }
  }
  return createHash("sha256").update(Buffer.from([0x5a])).update(u32(chunks.length)).update(Buffer.concat(chunks)).digest();
}

function signApkV2(apk, key, cert) {
  const end = apk.lastIndexOf(Buffer.from([0x50, 0x4b, 0x05, 0x06]));
  const directory = apk.readUInt32LE(end + 16);
  if (directory + apk.readUInt32LE(end + 12) !== end) throw new Error("central directory does not end at EOCD");
  const sections = [apk.subarray(0, directory), apk.subarray(directory, end), apk.subarray(end)];
  const rsaSha256 = 0x0103;
  const data = Buffer.concat([sequence([Buffer.concat([u32(rsaSha256), prefixed(apkV2Digest(sections))])]), sequence([cert]), u32(0)]);
  const signer = Buffer.concat([
    prefixed(data),
    sequence([Buffer.concat([u32(rsaSha256), prefixed(sign("sha256", data, key))])]),
    prefixed(createPublicKey(key).export({ type: "spki", format: "der" })),
  ]);
  const value = sequence([signer]);
  const pair = Buffer.concat([u64(4 + value.length), u32(0x7109871a), value]);
  const block = Buffer.concat([u64(pair.length + 24), pair, u64(pair.length + 24), Buffer.from("APK Sig Block 42")]);
  const record = Buffer.from(sections[2]);
  record.writeUInt32LE(directory + block.length, 16);
  return Buffer.concat([sections[0], block, sections[1], record]);
}

// --- Android device discovery and selection ---

function listDevices(adb) {
  const out = runCmd(adb, ["devices", "-l"], { capture: true });
  const ready = [];
  const other = [];
  for (const raw of out.split(/\r?\n/)) {
    const line = raw.trim();
    if (!line || line.startsWith("List of devices") || line.startsWith("*")) continue;
    const [serial, state, ...rest] = line.split(/\s+/);
    if (!serial || !state) continue;
    const modelField = rest.find((t) => t.startsWith("model:"));
    const model = modelField ? modelField.slice(6).replaceAll("_", " ") : "";
    if (state === "device") ready.push({ serial, model });
    else other.push({ serial, state });
  }
  return { ready, other };
}

function formatDevice(d) {
  return d.model ? `${d.model} (${d.serial})` : d.serial;
}

async function selectDevice(adb) {
  const { ready, other } = listDevices(adb);
  if (ready.length === 0) {
    console.error("No Android device ready.");
    for (const d of other) console.error(`  ${d.serial}: ${d.state}`);
    process.exit(1);
  }
  const envSerial = process.env.ANDROID_SERIAL;
  if (envSerial) {
    const match = ready.find((d) => d.serial === envSerial);
    if (!match) {
      console.error(`ANDROID_SERIAL=${envSerial} is not among ready devices:`);
      for (const d of ready) console.error(`  ${formatDevice(d)}`);
      process.exit(1);
    }
    return match;
  }
  if (ready.length === 1) return ready[0];
  if (!process.stdin.isTTY) {
    console.error("Multiple Android devices connected; set ANDROID_SERIAL to one of:");
    for (const d of ready) console.error(`  ${formatDevice(d)}`);
    process.exit(1);
  }

  console.log("Connected Android devices:");
  ready.forEach((d, i) => console.log(`  ${i + 1}) ${formatDevice(d)}`));
  const rl = createInterface({ input: process.stdin, output: process.stdout });
  try {
    while (true) {
      let answer;
      try {
        answer = (await rl.question(`Select device [1-${ready.length}] (default 1): `)).trim();
      } catch {
        process.exit(130);
      }
      if (!answer) return ready[0];
      const index = Number(answer);
      if (Number.isInteger(index) && index >= 1 && index <= ready.length) return ready[index - 1];
      const bySerial = ready.find((d) => d.serial === answer);
      if (bySerial) return bySerial;
      console.log(`Enter a number from 1 to ${ready.length}, or a device serial.`);
    }
  } finally {
    rl.close();
  }
}

// --- Build, pack, install, launch ---

const rawArgs = process.argv.slice(2);
if (rawArgs.includes("--help") || rawArgs.includes("-h")) {
  console.error("usage: bun scripts/run-android.js [--build-only] FILE_OR_URL... [--token <t>] [--head <file>] [--seek <s>] [--zoom <f>]");
  process.exit(2);
}
const buildOnly = rawArgs.includes("--build-only");
const appArgs = rawArgs.filter((a) => a !== "--build-only");

const sdk = findAndroidSdk();
const ndk = findAndroidNdk(sdk);
const buildTools = newest(join(sdk, "build-tools"));
const platformDir = newest(join(sdk, "platforms"));
if (!buildTools || !platformDir) throw new Error(`Android build-tools or platforms missing under ${sdk}`);

const adb = exe(join(sdk, "platform-tools", "adb"));
const device = buildOnly ? null : await selectDevice(adb);
if (device) console.log(`Target device: ${formatDevice(device)}`);

const toolchain = join(ndk, "build", "cmake", "android.toolchain.cmake");
const ninja = findNinja(sdk);
const configureArgs = [
  "-S", ROOT, "-B", BUILD,
  `-DCMAKE_TOOLCHAIN_FILE=${toolchain}`,
  "-DANDROID_ABI=arm64-v8a",
  "-DANDROID_PLATFORM=32",
  "-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON",
  "-DCMAKE_BUILD_TYPE=Release",
];
if (ninja) configureArgs.push("-G", "Ninja", `-DCMAKE_MAKE_PROGRAM=${ninja}`);

if (!existsSync(join(BUILD, "CMakeCache.txt"))) runCmd("cmake", configureArgs);
runCmd("cmake", ["--build", BUILD, "--target", "android_viewer"]);

mkdirSync(WORK, { recursive: true });
const unsignedApk = join(WORK, "unsigned.apk");
const alignedApk = join(WORK, "aligned.apk");
const finalApk = join(BUILD, "android-viewer.apk");
const libDir = join(BUILD, "lib", "arm64-v8a");

runCmd(exe(join(buildTools, "aapt2")), [
  "link", "-o", unsignedApk,
  "-I", join(platformDir, "android.jar"),
  "--manifest", join(ROOT, "examples", "android_viewer", "AndroidManifest.xml"),
]);

const apkWithLibs = appendZipEntries(readFileSync(unsignedApk), [
  { name: "lib/arm64-v8a/libandroid_viewer.so", data: readFileSync(join(libDir, "libandroid_viewer.so")) },
  { name: "lib/arm64-v8a/libgracia_sdk.so", data: readFileSync(join(libDir, "libgracia_sdk.so")) },
]);
writeFileSync(unsignedApk, apkWithLibs);

runCmd(exe(join(buildTools, "zipalign")), ["-f", "-p", "4", unsignedApk, alignedApk]);
writeFileSync(finalApk, signApkV2(readFileSync(alignedApk), ...debugSigningKey()));
console.log(`Built ${finalApk}`);
if (buildOnly) process.exit(0);

const adbRun = (args, opts) => runCmd(adb, ["-s", device.serial, ...args], opts);
const adbSpawn = (args, opts) => spawnCmd(adb, ["-s", device.serial, ...args], opts);

if (adbSpawn(["install", "-r", finalApk], { capture: true }).code !== 0) {
  adbSpawn(["uninstall", APP_ID], { capture: true });
  adbRun(["install", finalApk]);
}

const shellQuote = (s) => `'${s.replaceAll("'", "'\\''")}'`;
function pushFile(localPath) {
  const remote = `${DEVICE_FILES}/${basename(localPath)}`;
  const held = adbSpawn(["shell", `stat -c %s ${shellQuote(remote)} 2>/dev/null`], { capture: true }).out.trim();
  if (held !== String(statSync(localPath).size)) adbRun(["push", "-q", localPath, remote]);
  return basename(localPath);
}

adbRun(["shell", "mkdir", "-p", DEVICE_FILES]);
const switches = [];
for (let i = 0; i < appArgs.length; i++) {
  const a = appArgs[i];
  const localUrl = /^https?:\/\/(127\.0\.0\.1|localhost):(\d+)\//.exec(a);
  if (localUrl) adbRun(["reverse", `tcp:${localUrl[2]}`, `tcp:${localUrl[2]}`], { capture: true });

  if (a === "--head" && i + 1 < appArgs.length) {
    const headPath = appArgs[++i];
    switches.push("--head", existsSync(headPath) && statSync(headPath).isFile() ? pushFile(headPath) : headPath);
    continue;
  }
  if (!a.startsWith("-") && existsSync(a) && statSync(a).isFile()) {
    switches.push(pushFile(a));
    // Push a sidecar .grv.head file automatically when present.
    const sidecar = `${a}.head`;
    if (existsSync(sidecar) && statSync(sidecar).isFile()) pushFile(sidecar);
    continue;
  }
  switches.push(a);
}

const switchesFile = join(WORK, "switches.txt");
writeFileSync(switchesFile, switches.map((s) => `${s}\n`).join(""));
adbRun(["push", "-q", switchesFile, `${DEVICE_FILES}/switches.txt`]);
adbRun(["shell", "am", "force-stop", APP_ID]);
adbRun(["shell", "am", "start", "-n", `${APP_ID}/android.app.NativeActivity`], { capture: true });

console.log(`Running on ${formatDevice(device)}: adb -s ${device.serial} logcat -s gracia-viewer`);
