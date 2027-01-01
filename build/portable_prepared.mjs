// Assemble the portable EXE around a runtime that is already translated, as
// the web builder and the in-app updater do with a release's prepared one.
// release/reuse.py checks first that the kit would compile the same runtime.
//
//   node build/portable_prepared.mjs SITE APK MASTER OUT RUNTIME
import crypto from "node:crypto";
import fs from "node:fs";
import path from "node:path";
import {Readable} from "node:stream";
import {pipeline} from "node:stream/promises";
import {pathToFileURL} from "node:url";
import zlib from "node:zlib";
import {installFileFetch, patchMaster, fileSHA256} from "../recompiler/native/compile.mjs";
import portableKit from "./portable_kit.cjs";

const chunkSize = 4 * 1024 * 1024;

// The stored bytes are checked against the pack, and what they unpack to
// against the checksums that the installer will use.
async function checkRuntime(files, {size, chunks}) {
  async function* stored() {
    for (const {file, sha256} of files) {
      const hash = crypto.createHash("sha256");
      for await (const data of fs.createReadStream(file)) { hash.update(data); yield data; }
      if (hash.digest("hex") !== sha256) throw Error("Damaged " + path.basename(file));
    }
  }
  const unpacked = Readable.from(stored()).pipe(zlib.createGunzip());
  let hash = crypto.createHash("sha256"), filled = 0, total = 0, index = 0;
  const check = () => {
    if (hash.digest("hex") !== chunks[index++]) throw Error("The runtime does not match its checksums");
    hash = crypto.createHash("sha256"); filled = 0;
  };
  for await (let data of unpacked) {
    total += data.length;
    while (data.length) {
      const part = data.subarray(0, chunkSize - filled);
      hash.update(part); filled += part.length; data = data.subarray(part.length);
      if (filled === chunkSize) check();
    }
  }
  if (filled) check();
  if (total !== size || index !== chunks.length) throw Error("Incomplete runtime");
}

const [site, apkPath, masterPath, output, runtime] = process.argv.slice(2).map(p => path.resolve(p));
if (!runtime) throw Error("Give SITE APK MASTER OUT RUNTIME");
const kit = path.join(site, portableKit(site, apkPath));
const pack = JSON.parse(await fs.promises.readFile(path.join(runtime, "runtime.json"), "utf8"));
const files = pack.parts.map((part, i) => ({...part, file:path.join(runtime, "runtime.part" + String(i + 1).padStart(3, "0"))}));
await checkRuntime(files, pack);
installFileFetch();
const load = name => import(pathToFileURL(path.join(kit, name)));
const {packagePlayer} = await load("compiler.mjs");
const {openApk, patchedMember} = await load("apk.mjs");
const {verifyOriginalInputs} = await load("build-objects.mjs");
const plan = JSON.parse(await fs.promises.readFile(path.join(kit, "game-plan.json"), "utf8"));
const apk = await fs.openAsBlob(apkPath), master = await fs.openAsBlob(masterPath);
await verifyOriginalInputs(apk, master, plan);
const read = await openApk(apk);
const exe = await packagePlayer({apk, master, read, log:console.log,
  patchedMaster:new Blob([await patchMaster(kit, masterPath, plan.region)]),
  metadata:await patchedMember(read, plan.metadata),
  runtime:new Blob(await Promise.all(files.map(({file}) => fs.openAsBlob(file)))),
  runtimeInfo:{size:pack.size, chunks:pack.chunks}});
await pipeline(Readable.fromWeb(exe.stream()), fs.createWriteStream(output, {flags:"wx"}));
console.log("Built EXE SHA-256", await fileSHA256(output));
