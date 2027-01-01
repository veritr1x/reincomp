import {openApk,patchedMember} from "./apk.mjs";
import {buildObjects,profiles,verifyOriginalInputs} from "./build-objects.mjs";
import {openBuildCache} from "./compile-library.mjs";
import {WindowsToolchain} from "./toolchain.mjs";
import {playerMethods} from "./player-methods.mjs";
import {hasLivenessCall,routeLiveness} from "./liveness-edge.mjs";
import {linkPlayer} from "./gnu-link.mjs";
import {packageExe} from "./package-exe.mjs";

const base=new URL("./",import.meta.url);
// A build reads hundreds of megabytes over a dozen or more requests, so one dropped connection (Wi-Fi on a
// handheld, say) must not end it: a failed request or body is read again, up to four times in all.
async function get(name,read=res=>res) {
  for(let attempt=1;;attempt++){
    try{
      const res=await fetch(new URL(name,base));
      if(!res.ok){
        const error=Error("Unable to read "+name+" (HTTP "+res.status+")");
        error.permanent=res.status<500 && res.status!==408 && res.status!==429;
        throw error;
      }
      return await read(res);
    }catch(error){
      if(error.permanent)throw error;
      if(attempt===4)throw Error("Unable to download "+name+" after 4 attempts ("+error.message+"). Check the connection and build again.");
      await new Promise(resolve=>setTimeout(resolve,1000*2**(attempt-1)));
    }
  }
}
async function checked(name,expected,received,limit) {
  const blob=await get(name,async res=>{
    if(!received||!res.body)return res.blob();
    const reader=res.body.getReader(), chunks=[];
    let size=0;
    for(;;){
      const {done,value}=await reader.read();
      if(done)break;
      size+=value.length;
      if(size>limit){await reader.cancel();throw Error("Oversized runtime part")}
      chunks.push(value);
      received(size);
    }
    return new Blob(chunks);
  });
  const bytes=new Uint8Array(await crypto.subtle.digest("SHA-256",await blob.arrayBuffer()));
  if(Array.from(bytes,b=>b.toString(16).padStart(2,"0")).join("")!==expected)throw Error("Damaged browser kit file "+name);
  return blob;
}
export async function patchMaster(master,region="global"){
  if(!Object.hasOwn(profiles,region))throw Error("Unknown master data region");
  const worker=new Worker(new URL("./master-worker.js",base));
  try{return await new Promise((resolve,reject)=>{
    worker.onmessage=({data})=>data.error?reject(Error(data.error)):resolve(data.blob);
    worker.onerror=e=>reject(Error(e.message));worker.postMessage({master,profile:profiles[region]});
  })}finally{worker.terminate()}
}
async function brand(player,slots,read) {
  const edits=[];
  for(const slot of slots){
    const png=await read(slot.path);
    if(png.size!==slot.size)throw Error("Unexpected APK icon size");
    for(const offset of slot.offsets)edits.push({offset,png});
  }
  const parts=[];let pos=0;
  for(const {offset,png} of edits.sort((a,b)=>a.offset-b.offset)){
    if(offset<pos||offset+png.size>player.size)throw Error("Invalid Windows icon location");
    parts.push(player.slice(pos,offset),png);pos=offset+png.size;
  }
  return new Blob([...parts,player.slice(pos)]);
}

export async function runtimeDownload(parts,progress) {
  let total=0,done=0,last=0;
  for(const part of parts){
    if(!Number.isSafeInteger(part.size)||part.size<=0||part.size>32*1024*1024)throw Error("Invalid runtime part size");
    total+=part.size;
  }
  const blobs=[];
  progress?.({received:0,total});
  for(const [index,part] of parts.entries()){
    const report=progress&&((bytes)=>{
      const now=performance.now();
      if(now-last>=250&&bytes<part.size){
        last=now;
        progress({received:done+bytes,total});
      }
    });
    const file=await checked("runtime/runtime.part"+String(index+1).padStart(3,"0"),part.sha256,report,part.size);
    if(file.size!==part.size)throw Error("Truncated runtime part");
    blobs.push(file);
    done+=file.size;
    progress?.({received:done,total});
  }
  return new Blob(blobs);
}

async function preparedPlayer({apk,master,manifestHash,log,runtimeProgress,compileLocally,sharedTools,proxyProgress}) {
  if(!/^[0-9a-f]{64}$/.test(manifestHash))throw Error("Invalid prepared runtime identifier");
  const manifest=JSON.parse(await (await checked("runtime/runtime.json",manifestHash)).text());
  if(manifest.format!==1 || !Array.isArray(manifest.parts) || !manifest.parts.length ||
     !Number.isSafeInteger(manifest.size) || manifest.size<=0)throw Error("Invalid prepared runtime manifest");
  const kit=JSON.parse(await (await checked("kit.json",manifest.kitSHA256)).text());
  if(compileLocally){
    if(!kit.firstLaunchCompiler?.exeSHA256)throw Error("This release has no local Windows compiler.");
    return firstLaunchPlayer({apk,master,kit,log,sharedTools});
  }
  const plan=JSON.parse(await (await checked("game-plan.json",kit.files["game-plan.json"])).text());
  if((kit.region??"global")!==(plan.region??"global"))throw Error("The runtime kit and game plan target different regions.");
  await verifyOriginalInputs(apk,master,plan);
  const read=await openApk(apk);
  const metadata=await patchedMember(read,plan.metadata);
  log("Applying Bunker’s master data patch…");
  const patchedMaster=await patchMaster(master,plan.region);
  log("Loading the Windows runtime…");
  // Older launcher proxies buffer each part before returning it. Report
  // progress to those clients through their existing log hook.
  const runtime=await runtimeDownload(manifest.parts,runtimeProgress??(proxyProgress?undefined:
    ({received,total})=>log("Downloading runtime · "+Math.floor(received*100/total)+"%")));
  const runtimeInfo={size:manifest.size,chunks:manifest.chunks};
  return packagePlayer({apk,master,patchedMaster,metadata,runtime,runtimeInfo,read,log});
}

// With a first-launch kit, the site only prepares the inputs and packages
// the offline compiler. The downloaded launcher owns the entire translation.
export async function firstLaunchPlayer({apk,master,log,kit,patch=patchMaster,sharedTools=false}) {
  const plan=JSON.parse(await (await checked("game-plan.json",kit.files["game-plan.json"])).text());
  if((kit.region??"global")!==(plan.region??"global"))throw Error("The Windows kit and game plan target different regions.");
  await verifyOriginalInputs(apk,master,plan);
  const read=await openApk(apk), metadata=await patchedMember(read,plan.metadata);
  log("Applying Bunker’s master data patch…");
  const patchedMaster=await patch(master,plan.region);
  log("Loading the offline compiler. The EXE will compile the game on first launch.");
  const {parts,members}=kit.firstLaunchCompiler;
  const chunks=[];
  for(const name of parts){
    // Only the two project sites split the identical tools between them.
    // Offline builds and the launcher's loopback proxy serve both locally.
    let path=name;
    if(sharedTools&&name==="compiler.common01")path="../../bunker/windows/"+name;
    if(sharedTools&&name==="compiler.common02")path="../../reincomp/windows-jp/"+name;
    chunks.push(await checked(path,kit.files[name]));
  }
  const compiler=await openApk(new Blob(chunks));
  return packagePlayer({apk,master,patchedMaster,metadata,read,log,compiler,members});
}

export async function compileWindows({apk,master,log=()=>{},progress,workers,preparedRuntime,firstLaunch=false,
                                     compileLocally=false,sharedTools=false,runtimeProgress,proxyProgress=false}) {
  if(preparedRuntime!==undefined)return preparedPlayer({apk,master,manifestHash:preparedRuntime,log,
    runtimeProgress,compileLocally,sharedTools,proxyProgress});
  if(compileLocally)throw Error("Missing Windows release manifest");
  const kit=await (await get("kit.json")).json();
  if(firstLaunch===true){
    if(!kit.firstLaunchCompiler)throw Error("The selected kit has no offline compiler.");
    return firstLaunchPlayer({apk,master,log,kit});
  }
  if(kit.firstLaunchCompiler&&!kit.firstLaunchCompiler.exeSHA256)throw Error("The prepared Windows runtime is missing from this site.");
  const plan=await (await get("game-plan.json")).json();
  const recipe=await (await get("link/runtime-link.json")).json();
  if((recipe.region??"global")!==(plan.region??"global"))throw Error("The linker and game plan target different regions.");
  const compiled=await buildObjects({apk,master,workers,log,progress:state=>{
    progress?.(state);
    if(state.completed===state.count || state.completed%20===0)log(state.name+" · "+state.completed+" / "+state.count);
  }});
  log("Applying Bunker’s master data patch…");
  const patchedMaster=await patchMaster(master,plan.region);
  const read=await openApk(apk),il2cpp=plan.libraries.find(l=>l.name==="il2cpp");
  log("Compiling the Windows navigation, animation and garbage collection methods…");
  const files=await playerMethods(new WindowsToolchain(),await read(il2cpp.path),await patchedMember(read,il2cpp),
    await (await get(il2cpp.heads)).blob(),(await (await get("spring_group.entries")).text()).trim().split(/\s+/).map(Number),
    await (await get("aarch64.bc")).blob(),plan.region);
  for(const [name,digest] of Object.entries(recipe.files))files[name]=await checked("link/"+name,digest);
  const cache=await openBuildCache(compiled.generation),objects=[];
  try{
    for(const {objects:keys} of compiled.groups)for(const key of keys){
      const entry=await cache.get(key);
      if(!entry?.object)throw Error("Missing compiled object "+key);
      const name=key+".o";
      files[name]=hasLivenessCall(entry.targets,plan.region)?await routeLiveness(entry.object,plan.region):entry.object;
      objects.push("/src/"+name);
    }
  }finally{cache.close()}
  log("Linking the Windows game runtime…");
  const linked=await linkPlayer(files,recipe.arguments.flatMap(a=>a==="@game"?objects:[a]),log);
  try {
    return await packagePlayer({apk,master,patchedMaster,metadata:compiled.metadata,runtime:linked.file,read,log});
  }finally{await linked.remove()}
}

export async function packagePlayer({apk,master,patchedMaster,metadata,runtime,runtimeInfo,read,log,compiler,members:compilerFiles}) {
    const player=await (await get("player.json")).json();
    const {bunkerVersion}=await (await get("kit.json")).json();
    if(!/^\d+\.\d+\.\d+$/.test(bunkerVersion))throw Error("Invalid Windows kit version");
    log("Packaging the Windows game…");
    const pieces=[];
    for(const [path,hash] of player.parts)pieces.push(await checked(path,hash));
    const kit=await openApk(new Blob(pieces)),launcher=await brand(await kit("launcher.exe"),player.icons.launcher,read);
    async function* members(){
      for(const path of player.members){
        let blob=await kit(path);
        if(path==="game/WindowsPlayer.exe")blob=await brand(blob,player.icons.player,read);
        yield {path,blob};
      }
      if(compiler){
        for(const path of compilerFiles)yield {path,blob:await compiler(path)};
      }else{
        yield {path:"game/GuestRuntime.dll",blob:runtime,prepared:runtimeInfo};
      }
      yield {path:"game/windows-version.txt",blob:new Blob([bunkerVersion+"\n"])};
      yield {path:"data/original-master.bin.e",blob:master};
      yield {path:"data/import-master.bin.e",blob:patchedMaster};
      yield {path:"data/game-sound.apk",blob:apk};
      yield {path:"data/storage/files/il2cpp/Metadata/global-metadata.dat",blob:metadata};
      const notices=await (await get("../bundles/notices.json")).json(),chunks=[];
      for(const part of notices.parts){
        if(!/^notices\.zip(?:\.\d+)?$/.test(part))throw Error("Invalid Bunker notice pack");
        chunks.push(await (await get("../bundles/"+part)).blob());
      }
      const noticePack=new Blob(chunks);
      if(!noticePack.size||noticePack.size!==notices.size)throw Error("Incomplete Bunker notice pack");
      yield {path:"game/notices.zip",blob:noticePack};
    }
    return await packageExe(launcher,members(),{firstLaunch:!!compiler});
}
