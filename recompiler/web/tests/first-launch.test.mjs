import assert from "node:assert/strict";
import {readFile} from "node:fs/promises";
import test from "node:test";
import {profiles} from "../build-objects.mjs";
import {createHash} from "node:crypto";
import {compileWindows,runtimeDownload} from "../compiler.mjs";

const sha = text => createHash("sha256").update(text).digest("hex");

test("runtime progress spans parts and only reaches 100% after verification", async t => {
  const pieces = ["abc", "defgh"];
  const parts = pieces.map(data => ({sha256:sha(data),size:data.length}));
  const progress = [];
  t.mock.method(globalThis, "fetch", async url => new Response(pieces[Number(url.pathname.slice(-3))-1]));
  const blob = await runtimeDownload(parts, ({received,total}) => progress.push([received,total]));
  assert.equal(await blob.text(), "abcdefgh");
  assert.deepEqual(progress, [[0,8],[3,8],[8,8]]);
  pieces[1] = "xxxxx";
  progress.length = 0;
  await assert.rejects(runtimeDownload(parts, ({received}) => progress.push(received)), /Damaged browser kit/);
  assert.deepEqual(progress,[0,3]);
});

test("local mode requires a matching manifest and never silently downloads the runtime", async t => {
  const kit = JSON.stringify({files:{}});
  const manifest = JSON.stringify({format:1,size:1,parts:[{}],kitSHA256:sha(kit)});
  const fetched = [];
  t.mock.method(globalThis, "fetch", async url => {
    fetched.push(url.pathname.split("/").at(-1));
    return new Response(url.pathname.endsWith("kit.json")?kit:manifest);
  });
  await assert.rejects(compileWindows({preparedRuntime:sha(manifest),compileLocally:true}),/no local Windows compiler/);
  assert.deepEqual(fetched,["runtime.json","kit.json"]);
});

test("the browser and native builders verify the same regional masters", async () => {
  const regions = JSON.parse(await readFile(new URL("../../../game/regions.json", import.meta.url), "utf8"));
  assert.deepEqual(Object.keys(profiles).sort(), Object.keys(regions).sort());
  for (const [region, profile] of Object.entries(profiles)) {
    for (const key of ["masterSHA256", "patchedMasterSHA256", "masterTablesSHA256"]) {
      assert.equal(profile[key], regions[region][key], region + " " + key);
    }
  }
});

test("a damaged prepared runtime never switches to a first-launch build", async t => {
  const requested = [];
  t.mock.method(globalThis, "fetch", async url => {
    requested.push(url.pathname.split("/").slice(-2).join("/"));
    return new Response("damaged manifest");
  });
  await assert.rejects(compileWindows({preparedRuntime:"0".repeat(64), firstLaunch:true}),
    /Damaged browser kit file runtime\/runtime.json/);
  assert.deepEqual(requested, ["runtime/runtime.json"]);
});

test("the offline compiler requires an explicit site selection", async t => {
  t.mock.method(globalThis, "fetch", async url => {
    assert.ok(url.pathname.endsWith("/kit.json"));
    return Response.json({firstLaunchCompiler:{parts:["compiler.part01"]}});
  });
  await assert.rejects(compileWindows({}), /prepared Windows runtime is missing/);
});
