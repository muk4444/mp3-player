#pragma once
// ===== Webseiten des Players (im Flash gespeichert) =====
// SETUP_PAGE: Anmeldeseite beim Einrichten (Heimnetz und Passwort eingeben)
// APP_PAGE:   Dateiverwaltung mit den Bereichen des Players (Hochladen per Ziehen, Loeschen, Umbenennen)

static const char SETUP_PAGE[] = R"HTML(<!DOCTYPE html>
<html lang="de"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>MP3-Player einrichten</title>
<style>
*{box-sizing:border-box}body{margin:0;font-family:-apple-system,system-ui,Segoe UI,Roboto,sans-serif;background:#000;color:#ddd}
.w{max-width:420px;margin:0 auto;padding:22px 16px 40px}
h1{font-size:22px;color:#fff;margin:6px 0 4px}p{color:#999;line-height:1.45;margin:6px 0 14px}
.card{background:#14161c;border-radius:14px;padding:6px;margin:12px 0}
.net{display:flex;align-items:center;gap:10px;padding:12px;border-radius:10px;cursor:pointer;color:#eee}
.net:hover,.net.sel{background:#1959ce;color:#fff}.net .n{flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.bars{display:flex;gap:2px;align-items:flex-end;height:14px}.bars i{width:3px;background:#666;border-radius:1px}.bars i.on{background:#3aaeff}
.net.sel .bars i.on{background:#fff}
label{display:block;font-size:13px;color:#999;margin:14px 2px 6px}
input{width:100%;padding:13px 12px;font-size:16px;border-radius:10px;border:1px solid #2a2e38;background:#0c0d11;color:#fff}
input:focus{outline:none;border-color:#3aaeff}
.row{display:flex;gap:8px}.row input{flex:1}
button{font-size:16px;border:0;border-radius:10px;padding:13px 16px;cursor:pointer}
.main{width:100%;background:#1959ce;color:#fff;margin-top:18px;font-weight:600}.main:disabled{opacity:.5}
.sec{background:#22252e;color:#ddd}
#msg{margin-top:16px;padding:14px;border-radius:10px;display:none;line-height:1.5}
#msg.info{display:block;background:#14161c}#msg.ok{display:block;background:#123d24;color:#c8f5d6}#msg.err{display:block;background:#4a1520;color:#ffd0d8}
#msg a{color:#fff;font-weight:600}
.small{font-size:13px;color:#777;text-align:center;margin-top:22px}.small a{color:#3aaeff}
.spin{display:inline-block;width:14px;height:14px;border:2px solid #555;border-top-color:#3aaeff;border-radius:50%;animation:s 1s linear infinite;vertical-align:-2px;margin-right:6px}
@keyframes s{to{transform:rotate(360deg)}}
</style></head><body><div class="w">
<h1>MP3-Player einrichten</h1>
<p>Wähle dein WLAN zu Hause und gib das Passwort ein. Der Player verbindet sich dann damit, und du kannst im Browser Musik hochladen.</p>
<div class="card" id="nets"><div class="net"><span class="spin"></span>Suche WLANs …</div></div>
<button class="sec" id="again" style="width:100%">Neu suchen</button>
<label for="ssid">WLAN-Name</label>
<input id="ssid" autocomplete="off" autocapitalize="off" spellcheck="false">
<label for="pass">Passwort</label>
<div class="row"><input id="pass" type="password" autocomplete="off"><button class="sec" id="show">Zeigen</button></div>
<button class="main" id="go">Verbinden</button>
<div id="msg"></div>
<div class="small"><a href="/app">Ohne Heimnetz weiter zur Dateiverwaltung</a></div>
</div>
<script>
const $=id=>document.getElementById(id);
function esc(s){return s.replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]))}
function bars(r){const n=r>-55?4:r>-67?3:r>-78?2:1;let h='';for(let i=1;i<=4;i++)h+='<i class="'+(i<=n?'on':'')+'" style="height:'+(i*3+2)+'px"></i>';return '<span class="bars">'+h+'</span>'}
async function scan(again){
  try{const r=await fetch('/api/scan'+(again?'?again=1':''));const j=await r.json();
    if(j.busy){setTimeout(()=>scan(false),1200);return}
    j.nets.sort((a,b)=>b.r-a.r);
    $('nets').innerHTML=j.nets.length?j.nets.map(n=>'<div class="net" data-s="'+esc(n.s)+'">'+bars(n.r)+'<span class="n">'+esc(n.s)+'</span>'+(n.l?'🔒':'')+'</div>').join(''):'<div class="net">Kein WLAN gefunden</div>';
    document.querySelectorAll('.net[data-s]').forEach(e=>e.onclick=()=>{document.querySelectorAll('.net').forEach(x=>x.classList.remove('sel'));e.classList.add('sel');$('ssid').value=e.dataset.s;$('pass').focus()});
  }catch(e){setTimeout(()=>scan(false),2000)}
}
$('again').onclick=()=>{$('nets').innerHTML='<div class="net"><span class="spin"></span>Suche WLANs …</div>';scan(true)};
$('show').onclick=()=>{const p=$('pass');p.type=p.type=='password'?'text':'password';$('show').textContent=p.type=='password'?'Zeigen':'Verbergen'};
function msg(cls,html){const m=$('msg');m.className=cls;m.innerHTML=html}
$('go').onclick=async()=>{
  const ssid=$('ssid').value.trim(),pass=$('pass').value;
  if(!ssid){msg('err','Bitte ein WLAN wählen oder den Namen eintippen.');return}
  $('go').disabled=true;
  msg('info','<span class="spin"></span>Verbinde mit „'+esc(ssid)+'“ … Falls diese Seite gleich nicht mehr reagiert: Das Ergebnis steht auch auf dem Display des Players.');
  const b=new URLSearchParams();b.set('ssid',ssid);b.set('pass',pass);
  try{await fetch('/api/wifi',{method:'POST',body:b})}catch(e){}
  poll(0);
};
async function poll(n){
  try{const j=await (await fetch('/api/wifistatus')).json();
    if(j.state=='ok'){$('go').disabled=false;
      msg('ok','<b>Verbunden mit „'+esc(j.ssid)+'“.</b><br>Verbinde dein Handy oder deinen Computer wieder mit diesem WLAN und öffne im Browser:<br><a href="http://'+j.host+'">http://'+j.host+'</a><br>oder <a href="http://'+j.ip+'">http://'+j.ip+'</a><br><br>Das Einrichtungs-WLAN „MP3-Player“ geht in 1–2 Minuten von selbst aus.');return}
    if(j.state=='failed'){$('go').disabled=false;msg('err','Verbindung mit „'+esc(j.ssid)+'“ hat nicht geklappt. Stimmt das Passwort? Der Player kann nur 2,4-GHz-WLANs nutzen.');return}
  }catch(e){}
  if(n<60)setTimeout(()=>poll(n+1),1000);
}
scan(false);
</script></body></html>)HTML";

static const char APP_PAGE[] = R"HTML(<!DOCTYPE html>
<html lang="de"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>MP3-Player</title>
<style>
:root{--hl:#1959ce;--ac:#3aaeff;--bg:#000;--panel:#14161c;--panel2:#1c1f27;--txt:#cfd3dc;--dim:#7b8090;--red:#f0405a}
*{box-sizing:border-box}html,body{height:100%}
body{margin:0;font-family:-apple-system,system-ui,Segoe UI,Roboto,sans-serif;background:var(--bg);color:var(--txt);font-size:15px}
a{color:var(--ac)}button{font:inherit;cursor:pointer}
.app{display:flex;min-height:100%}
nav{width:250px;flex:none;background:#08090c;border-right:1px solid #1a1c22;padding:18px 10px;position:sticky;top:0;height:100vh;overflow:auto}
.logo{display:flex;align-items:center;gap:10px;color:#fff;font-weight:700;font-size:18px;padding:0 8px 16px}
.cat{display:flex;align-items:center;gap:12px;padding:8px;border-radius:12px;cursor:pointer;margin-bottom:4px;color:var(--txt);user-select:none}
.cat:hover{background:var(--panel)}.cat.sel{background:var(--hl);color:#fff}
.cat .l{font-weight:600}.cat .s{font-size:12px;color:var(--dim)}.cat.sel .s{color:#c8d7ff}
.cat.drop{outline:2px dashed var(--ac);outline-offset:-2px}
.tile{width:38px;height:38px;border-radius:9px;display:flex;align-items:center;justify-content:center;flex:none}
.tile svg{width:22px;height:22px;fill:#fff}
.disk{margin:18px 8px 0;font-size:12px;color:var(--dim)}.disk .bar{height:6px;background:#22252e;border-radius:3px;margin:6px 0;overflow:hidden}.disk .bar i{display:block;height:100%;background:var(--ac)}
main{flex:1;min-width:0;padding:18px 24px 120px}
.top{display:flex;align-items:center;gap:10px;flex-wrap:wrap;margin-bottom:14px}
.crumbs{flex:1;min-width:200px;font-size:20px;color:#fff;font-weight:700;display:flex;flex-wrap:wrap;align-items:center;gap:4px}
.crumbs span{cursor:pointer;opacity:.6}.crumbs span:last-child{opacity:1;cursor:default}.crumbs b{opacity:.4;font-weight:400;margin:0 2px}
.btn{background:var(--panel2);color:#e6e8ee;border:0;border-radius:10px;padding:9px 13px;display:inline-flex;align-items:center;gap:6px}
.btn:hover{background:#262a35}.btn.pri{background:var(--hl);color:#fff}.btn.pri:hover{background:#2468e0}
.btn svg{width:16px;height:16px;fill:currentColor}
.hint{background:var(--panel);border:2px dashed #2a2e3a;border-radius:14px;padding:16px 18px;color:var(--dim);margin-bottom:16px;line-height:1.45}
.hint b{color:var(--txt)}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:16px;margin-bottom:22px}
.card{background:var(--panel);border-radius:14px;padding:10px;cursor:pointer;position:relative;transition:background .15s}
.card:hover{background:var(--panel2)}.card.drop{outline:3px solid var(--ac);background:#132544}
.cv{aspect-ratio:1;border-radius:10px;overflow:hidden;display:flex;align-items:center;justify-content:center;margin-bottom:8px;background:#22252e}
.cv img{width:100%;height:100%;object-fit:cover;display:block}.cv svg{width:44%;height:44%;fill:rgba(255,255,255,.9)}
.card .n{color:#fff;font-weight:600;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.card .acts{position:absolute;top:14px;right:14px;display:none;gap:4px}.card:hover .acts{display:flex}
.ib{width:30px;height:30px;border:0;border-radius:8px;background:rgba(0,0,0,.65);color:#fff;display:flex;align-items:center;justify-content:center;padding:0}
.ib:hover{background:var(--hl)}.ib.del:hover{background:var(--red)}.ib svg{width:15px;height:15px;fill:currentColor}
.list{background:var(--panel);border-radius:14px;overflow:hidden}
.trk{display:flex;align-items:center;gap:12px;padding:8px 12px;border-bottom:1px solid #1d2029}
.trk:last-child{border-bottom:0}.trk:hover{background:var(--panel2)}
.trk .no{width:26px;text-align:right;color:var(--dim);font-variant-numeric:tabular-nums;flex:none}
.trk .th{width:36px;height:36px;border-radius:6px;flex:none;background:#22252e;overflow:hidden;display:flex;align-items:center;justify-content:center}
.trk .th img{width:100%;height:100%;object-fit:cover}.trk .th svg{width:18px;height:18px;fill:var(--dim)}
.trk .tx{flex:1;min-width:0}.trk .t{color:#fff;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.trk .a{font-size:12px;color:var(--dim);overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.trk .sz{font-size:12px;color:var(--dim);flex:none}.trk .acts{display:flex;gap:4px;opacity:.35}.trk:hover .acts{opacity:1}
.trk .ib{background:transparent;color:var(--txt)}.trk .ib:hover{background:var(--hl);color:#fff}.trk .ib.del:hover{background:var(--red)}
.empty{color:var(--dim);padding:30px;text-align:center}
#over{position:fixed;inset:0;background:rgba(10,30,70,.55);border:4px dashed var(--ac);display:none;align-items:center;justify-content:center;z-index:20;pointer-events:none}
#over div{background:#0c0d11;color:#fff;padding:18px 26px;border-radius:14px;font-size:18px;font-weight:600}
#q{position:fixed;right:18px;bottom:18px;width:360px;max-width:calc(100% - 36px);background:#101219;border:1px solid #262a35;border-radius:14px;padding:14px;display:none;z-index:30;box-shadow:0 10px 40px #000a}
#q .h{display:flex;justify-content:space-between;align-items:center;color:#fff;font-weight:600;margin-bottom:8px}
#q .f{font-size:13px;color:var(--dim);white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
#q .bar{height:6px;background:#22252e;border-radius:3px;margin:8px 0;overflow:hidden}#q .bar i{display:block;height:100%;width:0;background:var(--ac);transition:width .2s}
#q .err{font-size:12px;color:#ff9aab;max-height:90px;overflow:auto;margin-top:6px}
#toast{position:fixed;left:50%;bottom:22px;transform:translateX(-50%);background:#1c1f27;color:#fff;padding:11px 18px;border-radius:22px;display:none;z-index:40;border:1px solid #333;max-width:90%}
#player{position:fixed;left:0;right:0;bottom:0;background:#0c0d11;border-top:1px solid #222;padding:8px 16px;display:none;align-items:center;gap:12px;z-index:25}
#player audio{flex:1;height:36px}
@media(max-width:760px){
  .app{display:block}nav{width:auto;height:auto;position:static;border-right:0;border-bottom:1px solid #1a1c22;padding:10px 8px;display:flex;overflow-x:auto;gap:6px}
  .logo,.disk{display:none}#cats{display:flex;gap:6px}.top .btn{padding:8px 10px;font-size:13px}.crumbs{min-width:100%}.cat{flex-direction:column;gap:4px;padding:6px 8px;min-width:76px;margin:0}.cat .s{display:none}.cat .l{font-size:12px}
  main{padding:14px 12px 120px}.grid{grid-template-columns:repeat(auto-fill,minmax(120px,1fr));gap:10px}.card .acts{display:flex}
  .trk .sz{display:none}.trk .acts{opacity:1}
}
</style></head><body>
<div class="app">
<nav id="nav"><div class="logo"><div class="tile" style="background:var(--hl)"><svg viewBox="0 0 24 24"><path d="M12 3a9 9 0 100 18 9 9 0 000-18zm0 12.5a3.5 3.5 0 110-7 3.5 3.5 0 010 7zm0-5a1.5 1.5 0 100 3 1.5 1.5 0 000-3z"/></svg></div>MP3-Player</div>
<div id="cats"></div>
<div class="disk" id="disk"></div></nav>
<main>
<div class="top"><div class="crumbs" id="crumbs"></div>
<button class="btn" id="bNew"><svg viewBox="0 0 24 24"><path d="M10 4l2 2h8a2 2 0 012 2v10a2 2 0 01-2 2H4a2 2 0 01-2-2V6a2 2 0 012-2h6zm3 6h-2v2H9v2h2v2h2v-2h2v-2h-2v-2z"/></svg>Neuer Ordner</button>
<button class="btn" id="bDir"><svg viewBox="0 0 24 24"><path d="M10 4l2 2h8a2 2 0 012 2v10a2 2 0 01-2 2H4a2 2 0 01-2-2V6a2 2 0 012-2h6z"/></svg>Ordner hochladen</button>
<button class="btn pri" id="bAdd"><svg viewBox="0 0 24 24"><path d="M11 16V7.8L8.4 10.4 7 9l5-5 5 5-1.4 1.4L13 7.8V16h-2zm-6 4v-2h14v2H5z"/></svg>Dateien hochladen</button>
</div>
<div id="hint" class="hint"></div>
<div id="view"></div>
</main></div>
<input type="file" id="fFiles" multiple accept="audio/*,.mp3,.m4a,.aac,.flac,.wav,.ogg,.oga,.opus,.m3u,.m3u8,.jpg,.jpeg,.png" hidden>
<input type="file" id="fDir" webkitdirectory multiple hidden>
<div id="over"><div id="overT">Hier ablegen</div></div>
<div id="q"><div class="h"><span id="qT">Hochladen</span><button class="btn" id="qX" style="padding:5px 10px">Abbrechen</button></div>
<div class="f" id="qF"></div><div class="bar"><i id="qB"></i></div><div class="f" id="qS"></div><div class="err" id="qE"></div></div>
<div id="player"><span id="pN" style="max-width:40%;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;color:#fff"></span><audio id="au" controls></audio><button class="ib" id="pX">✕</button></div>
<div id="toast"></div>
<script>
const IC={
disc:'<path d="M12 2a10 10 0 100 20 10 10 0 000-20zm0 13.5a3.5 3.5 0 110-7 3.5 3.5 0 010 7zm0-5a1.5 1.5 0 100 3 1.5 1.5 0 000-3z"/>',
person:'<path d="M12 12a4.5 4.5 0 100-9 4.5 4.5 0 000 9zm0 2c-4.4 0-8 2.2-8 5v2h16v-2c0-2.8-3.6-5-8-5z"/>',
list:'<path d="M3 5h12v2H3zm0 4h12v2H3zm0 4h8v2H3zm14-8h4v2h-2v8.5A2.5 2.5 0 1117 13V5z"/>',
heart:'<path d="M12 21l-1.5-1.3C5 15 2 12.3 2 8.8 2 6 4.2 4 7 4c1.6 0 3.1.7 4.1 1.9h1.8C13.9 4.7 15.4 4 17 4c2.8 0 5 2 5 4.8 0 3.5-3 6.2-8.5 10.9z"/>',
book:'<path d="M5 3h11a3 3 0 013 3v15H7a3 3 0 01-3-3V5a2 2 0 011-2zm2 14a1 1 0 000 2h10v-2H7z"/>',
mic:'<path d="M12 14a3 3 0 003-3V5a3 3 0 00-6 0v6a3 3 0 003 3zm5-3a5 5 0 01-10 0H5a7 7 0 006 6.9V21h2v-3.1A7 7 0 0019 11h-2z"/>',
note:'<path d="M10 3v10.6A3.5 3.5 0 1012 17V7h6V3h-8z"/>',
folder:'<path d="M10 4l2 2h8a2 2 0 012 2v10a2 2 0 01-2 2H4a2 2 0 01-2-2V6a2 2 0 012-2h6z"/>',
img:'<path d="M4 4h16a2 2 0 012 2v12a2 2 0 01-2 2H4a2 2 0 01-2-2V6a2 2 0 012-2zm1 13h14l-4.5-6-3.5 4.5-2.5-3z"/>',
del:'<path d="M9 3h6l1 2h4v2H4V5h4l1-2zm-3 6h12l-1 12H7L6 9z"/>',
ren:'<path d="M3 17.2V21h3.8L17.9 9.9l-3.8-3.8L3 17.2zM20.7 7a1 1 0 000-1.4l-2.3-2.3a1 1 0 00-1.4 0l-1.8 1.8 3.8 3.8L20.7 7z"/>',
play:'<path d="M8 5v14l11-7z"/>',
dl:'<path d="M11 4h2v8.2l2.6-2.6L17 11l-5 5-5-5 1.4-1.4 2.6 2.6V4zM5 18h14v2H5z"/>'};
const svg=n=>'<svg viewBox="0 0 24 24">'+IC[n]+'</svg>';
// Bereiche wie am Player. alt = andere Schreibweisen des Ordners auf der Karte
const CATS=[
 {id:'alben',l:'Alben',d:'Alben',alt:['Album'],ic:'disc',c:'rgb(225,90,70)',grp:1,
  h:'<b>Ein Ordner pro Album.</b> Zieh ganze Album-Ordner hierher. Einzelne Titel kommen in einen neuen Ordner (der Name wird aus den Tags vorgeschlagen).'},
 {id:'kuenstler',l:'Künstler',d:'Künstler',alt:['Kuenstler','Interpreten'],ic:'person',c:'rgb(80,135,230)',grp:2,
  h:'<b>Ein Ordner pro Künstler, darin gern ein Ordner pro Album.</b> Einzelne Titel werden unter „Künstler/Album“ einsortiert.'},
 {id:'playlisten',l:'Playlisten',d:'Playlisten',alt:['Playlists'],ic:'list',c:'rgb(150,95,220)',grp:1,
  h:'<b>Ein Ordner pro Playlist</b> oder .m3u/.m3u8-Dateien. Einzelne Titel kommen in eine neue Playlist.'},
 {id:'favoriten',l:'Favoriten',d:'Favoriten',alt:['Favorites'],ic:'heart',c:'rgb(230,65,110)',grp:0,
  h:'<b>Lieblingslieder einfach hineinziehen.</b> Am Player mit dem Herz markierte Titel erscheinen dort ebenfalls.'},
 {id:'hoerbuecher',l:'Hörbücher',d:'Hörbücher',alt:['Hoerbuecher','Hörspiele'],ic:'book',c:'rgb(225,155,45)',grp:1,
  h:'<b>Ein Ordner pro Buch.</b> Der Player merkt sich, wo du aufgehört hast.'},
 {id:'podcasts',l:'Podcasts',d:'Podcasts',alt:['Podcast'],ic:'mic',c:'rgb(50,175,165)',grp:1,
  h:'<b>Ein Ordner pro Podcast.</b> Der Player merkt sich die Stelle in jeder Folge.'}];
const AUDIO=['mp3','m4a','aac','flac','wav','ogg','oga','opus'],IMG=['jpg','jpeg','png'],PL=['m3u','m3u8'];
const $=id=>document.getElementById(id);
const ext=n=>(n.lastIndexOf('.')>0?n.slice(n.lastIndexOf('.')+1):'').toLowerCase();
const esc=s=>String(s).replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const fold=s=>s.normalize('NFD').replace(/[̀-ͯ]/g,'').toLowerCase();
const join=(a,b)=>(a=='/'?'':a)+'/'+b;
const q=o=>Object.entries(o).map(([k,v])=>k+'='+encodeURIComponent(v)).join('&');
function size(b){return b>=1e9?(b/1e9).toFixed(1)+' GB':b>=1e6?(b/1e6).toFixed(1)+' MB':Math.max(1,Math.round(b/1e3))+' KB'}
function clean(n){return n.replace(/[\\:*?"<>|\x00-\x1f]/g,'_').replace(/\//g,'-').replace(/[. ]+$/,'').trim()||'Ohne Namen'}
function toast(t,ms){const e=$('toast');e.textContent=t;e.style.display='block';clearTimeout(e._t);e._t=setTimeout(()=>e.style.display='none',ms||3000)}
async function api(u,post){const r=await fetch(u,post?{method:'POST'}:{});let j={};try{j=await r.json()}catch(e){}if(!r.ok||j.ok===false)throw new Error(j.error||('Fehler '+r.status));return j}

let cat=CATS[0],path='/'+cat.d,dirs={};
async function resolveDirs(){
  try{const j=await api('/api/list?'+q({path:'/'}));
    for(const c of CATS){const names=[c.d,...c.alt].map(fold);const m=j.items.find(i=>i.d&&names.includes(fold(i.n)));dirs[c.id]=m?'/'+m.n:'/'+c.d}
  }catch(e){for(const c of CATS)dirs[c.id]='/'+c.d}
}
function drawCats(){
  $('cats').innerHTML=CATS.map(c=>'<div class="cat'+(c==cat?' sel':'')+'" data-id="'+c.id+'"><div class="tile" style="background:'+c.c+'">'+svg(c.ic)+'</div><div><div class="l">'+c.l+'</div><div class="s" id="cs_'+c.id+'"></div></div></div>').join('');
  document.querySelectorAll('.cat').forEach(e=>{const c=CATS.find(x=>x.id==e.dataset.id);
    e.onclick=()=>{cat=c;path=dirs[c.id];drawCats();load()};
    dropTarget(e,()=>dirs[c.id],()=>c)});
}
async function info(){
  try{const j=await api('/api/info');
    $('disk').innerHTML='Speicherkarte<div class="bar"><i style="width:'+(100*j.used/Math.max(1,j.total)).toFixed(1)+'%"></i></div>'+size(j.total-j.used)+' frei von '+size(j.total)+(j.ssid?'<br><br>WLAN: '+esc(j.ssid)+'<br>'+esc(j.host):'')+(j.pending?'<br><br><span style="color:var(--ac)">Player liest neue Titel ein …</span>':'');
  }catch(e){}
}
function crumbs(){
  const base=dirs[cat.id],rest=path.slice(base.length).split('/').filter(Boolean);
  let h='<span data-p="'+esc(base)+'">'+cat.l+'</span>',p=base;
  for(const r of rest){p+='/'+r;h+='<b>›</b><span data-p="'+esc(p)+'">'+esc(r)+'</span>'}
  $('crumbs').innerHTML=h;
  document.querySelectorAll('.crumbs span').forEach(e=>e.onclick=()=>{path=e.dataset.p;load()});
}
let loadId=0;
async function load(){
  const id=++loadId;crumbs();
  $('hint').innerHTML=path==dirs[cat.id]?cat.h+'<br>Dateien oder Ordner einfach auf diese Seite oder auf einen Ordner ziehen.':'Dateien hierher ziehen, um sie zu <b>'+esc(path.split('/').pop())+'</b> hinzuzufügen.';
  let j;
  try{j=await api('/api/list?'+q({path}))}catch(e){j={items:[]}}
  if(id!=loadId)return;
  const ds=j.items.filter(i=>i.d),fs=j.items.filter(i=>!i.d);
  if(path==dirs[cat.id]){const s=$('cs_'+cat.id);if(s)s.textContent=ds.length?ds.length+(ds.length==1?' Ordner':' Ordner'):(fs.length?fs.length+' Dateien':'leer')}
  let h='';
  if(ds.length){h+='<div class="grid">'+ds.map((d,i)=>'<div class="card" data-i="'+i+'"><div class="cv" style="background:'+cat.c+'">'+svg(cat.grp==2&&path==dirs[cat.id]?'person':'folder')+'</div><div class="n" title="'+esc(d.n)+'">'+esc(d.n)+'</div><div class="acts"><button class="ib" data-a="ren" title="Umbenennen">'+svg('ren')+'</button><button class="ib del" data-a="del" title="Löschen">'+svg('del')+'</button></div></div>').join('')+'</div>'}
  if(fs.length){h+='<div class="list">'+fs.map((f,i)=>{const e=ext(f.n),au=AUDIO.includes(e);
    return '<div class="trk" data-i="'+i+'"><div class="no">'+(au?i+1:'')+'</div><div class="th">'+svg(au?'note':IMG.includes(e)?'img':'list')+'</div><div class="tx"><div class="t">'+esc(f.n.replace(/\.[^.]+$/,''))+'</div><div class="a">'+esc(e.toUpperCase())+'</div></div><div class="sz">'+size(f.s)+'</div><div class="acts">'+(au?'<button class="ib" data-a="play" title="Anhören">'+svg('play')+'</button>':'')+'<button class="ib" data-a="dl" title="Herunterladen">'+svg('dl')+'</button><button class="ib" data-a="ren" title="Umbenennen">'+svg('ren')+'</button><button class="ib del" data-a="del" title="Löschen">'+svg('del')+'</button></div></div>'}).join('')+'</div>'}
  if(!ds.length&&!fs.length)h='<div class="empty">Noch leer. Zieh Musik hierher oder tippe auf „Dateien hochladen“.</div>';
  $('view').innerHTML=h;
  document.querySelectorAll('.card').forEach(e=>{const d=ds[e.dataset.i],p=join(path,d.n);
    e.onclick=ev=>{const a=ev.target.closest('[data-a]');if(a){ev.stopPropagation();act(a.dataset.a,p,true);return}path=p;load()};
    dropTarget(e,()=>p,()=>null);
    const img=new Image();img.loading='lazy';img.onload=()=>{const cv=e.querySelector('.cv');cv.innerHTML='';cv.style.background='';cv.appendChild(img)};img.src='/api/cover?'+q({path:p});
  });
  document.querySelectorAll('.trk').forEach(e=>{const f=fs[e.dataset.i],p=join(path,f.n);
    e.querySelectorAll('[data-a]').forEach(b=>b.onclick=()=>act(b.dataset.a,p,false))});
  // Titel aus den Tags nachladen
  if(fs.some(f=>AUDIO.includes(ext(f.n)))){
    try{const t=await api('/api/tags?'+q({path}));if(id!=loadId)return;
      let any=false;
      document.querySelectorAll('.trk').forEach(e=>{const f=fs[e.dataset.i],x=t[f.n];if(!x)return;
        if(x.t)e.querySelector('.t').textContent=x.t;
        e.querySelector('.a').textContent=[x.a,x.al].filter(Boolean).join(' – ')||ext(f.n).toUpperCase();
        if(x.n)e.querySelector('.no').textContent=x.n;
        if(x.c&&!any){any=true}
        if(x.c){const img=new Image();img.loading='lazy';img.onload=()=>{const th=e.querySelector('.th');th.innerHTML='';th.appendChild(img)};img.src='/api/cover?'+q({path:join(path,f.n)})}
      });
    }catch(e){}
  }
}
async function act(a,p,isDir){
  const name=p.split('/').pop();
  if(a=='play'){$('au').src='/api/file?'+q({path:p});$('pN').textContent=name;$('player').style.display='flex';$('au').play();return}
  if(a=='dl'){location.href='/api/file?'+q({path:p,dl:1});return}
  if(a=='del'){
    if(!confirm((isDir?'Ordner „'+name+'“ mit allem Inhalt':'„'+name+'“')+' wirklich vom Player löschen?'))return;
    try{await api('/api/delete?'+q({path:p}),1);toast('Gelöscht');load();info()}catch(e){toast(e.message)}
    return}
  if(a=='ren'){
    const n=prompt('Neuer Name:',name);if(!n||n==name)return;
    try{await api('/api/rename?'+q({from:p,to:join(p.slice(0,p.lastIndexOf('/'))||'/',clean(n))}),1);load()}catch(e){toast(e.message)}
  }
}
$('bNew').onclick=async()=>{const n=prompt('Name des neuen Ordners:');if(!n)return;
  try{await api('/api/mkdir?'+q({path:join(path,clean(n))}),1);load()}catch(e){toast(e.message)}};
$('bAdd').onclick=()=>$('fFiles').click();
$('bDir').onclick=()=>$('fDir').click();
$('fFiles').onchange=e=>{const l=[...e.target.files].map(f=>({f,r:f.name}));e.target.value='';upload(l,path,catOf(path))};
$('fDir').onchange=e=>{const l=[...e.target.files].map(f=>({f,r:f.webkitRelativePath||f.name}));e.target.value='';upload(l,path,catOf(path))};
function catOf(p){return CATS.find(c=>p==dirs[c.id]||p.startsWith(dirs[c.id]+'/'))||cat}

// ---------- Ziehen und Ablegen ----------
let dragDepth=0,dropTo=null;
function dropTarget(el,getPath,getCat){
  el.addEventListener('dragover',e=>{e.preventDefault();e.stopPropagation();el.classList.add('drop');dropTo={p:getPath(),c:getCat()};$('overT').textContent='In „'+getPath().split('/').pop()+'“ ablegen'});
  el.addEventListener('dragleave',()=>{el.classList.remove('drop');dropTo=null});
  el.addEventListener('drop',e=>{e.preventDefault();e.stopPropagation();el.classList.remove('drop');hideOver();handleDrop(e.dataTransfer,getPath(),getCat())});
}
function hideOver(){dragDepth=0;$('over').style.display='none'}
window.addEventListener('dragenter',e=>{if(!e.dataTransfer||![...e.dataTransfer.types].includes('Files'))return;dragDepth++;$('over').style.display='flex'});
window.addEventListener('dragleave',()=>{if(--dragDepth<=0)hideOver()});
window.addEventListener('dragover',e=>{e.preventDefault();if(!dropTo)$('overT').textContent='In „'+path.split('/').pop()+'“ ablegen'});
window.addEventListener('drop',e=>{e.preventDefault();hideOver();if(e.dataTransfer)handleDrop(e.dataTransfer,path,null)});
async function handleDrop(dt,target,c){
  const entries=[...dt.items].map(i=>i.webkitGetAsEntry&&i.webkitGetAsEntry()).filter(Boolean);
  let list=[];
  if(entries.length){for(const en of entries)await walk(en,'',list)}
  else list=[...dt.files].map(f=>({f,r:f.name}));
  upload(list,target,c||catOf(target));
}
function walk(en,pre,out){return new Promise(res=>{
  if(en.isFile){en.file(f=>{out.push({f,r:pre+en.name});res()},()=>res())}
  else if(en.isDirectory){const rd=en.createReader(),all=[];
    const next=()=>rd.readEntries(async es=>{if(!es.length){for(const x of all)await walk(x,pre+en.name+'/',out);res()}else{all.push(...es);next()}},()=>res());next()}
  else res()})}

// ---------- ID3-Tags im Browser lesen (fuer Ordnernamen-Vorschlag) ----------
function txt(d,enc){let t;try{if(enc==0)t=new TextDecoder('latin1').decode(d);else if(enc==3)t=new TextDecoder('utf-8').decode(d);
  else if(enc==1)t=new TextDecoder(d[0]==0xFE?'utf-16be':'utf-16le').decode(d.subarray(2));else t=new TextDecoder('utf-16be').decode(d)}catch(e){t=''}
  return t.split('\0')[0].trim()}
async function id3(file){try{
  const b=new Uint8Array(await file.slice(0,262144).arrayBuffer());
  if(b[0]!=73||b[1]!=68||b[2]!=51||b[3]<3)return{};
  const v=b[3],ss=(o)=>(b[o]<<21)|(b[o+1]<<14)|(b[o+2]<<7)|b[o+3],be=(o)=>((b[o]<<24)|(b[o+1]<<16)|(b[o+2]<<8)|b[o+3])>>>0;
  let p=10;const end=Math.min(b.length,10+ss(6)),r={};
  if(b[5]&0x40)p+=v==4?ss(10):be(10)+4;
  while(p+10<=end){const id=String.fromCharCode(b[p],b[p+1],b[p+2],b[p+3]);if(!/^[A-Z0-9]{4}$/.test(id))break;
    const s=v==4?ss(p+4):be(p+4);if(s<=0)break;
    if((id=='TALB'||id=='TPE1'||id=='TPE2')&&p+10+s<=end)r[id]=txt(b.subarray(p+11,p+10+s),b[p+10]);
    p+=10+s}
  return r}catch(e){return{}}}

// ---------- Hochladen ----------
let queue=[],running=false,cancel=false,xhr=null,stats={done:0,total:0,bytes:0,sent:0,errs:[]};
async function upload(list,target,c){
  let skipped=[];
  list=list.filter(x=>{const n=x.r.split('/').pop(),e=ext(n);
    if(n.startsWith('.')||x.r.split('/').some(s=>s.startsWith('.')))return false;
    if(AUDIO.includes(e)||IMG.includes(e)||PL.includes(e))return true;
    skipped.push(n);return false});
  if(skipped.length)toast(skipped.length+' Datei(en) übersprungen (Format nicht abspielbar): '+skipped.slice(0,3).join(', ')+(skipped.length>3?' …':''),6000);
  if(!list.length)return;
  // Lose Titel direkt in einen Bereich (z.B. Alben): in einen eigenen Ordner legen
  const atRoot=c&&target==dirs[c.id];
  const loose=list.filter(x=>!x.r.includes('/')&&!PL.includes(ext(x.r)));
  if(atRoot&&c.grp&&loose.length){
    const tags=await id3(loose.find(x=>ext(x.r)=='mp3')?.f||loose[0].f);
    const artist=tags.TPE2||tags.TPE1||'',album=tags.TALB||'';
    let def=c.grp==2?(artist||'Künstler')+'/'+(album||'Album'):(c.id=='playlisten'?'Neue Playlist':album||(c.id=='alben'?'Neues Album':'Neuer Ordner'));
    const n=prompt(c.grp==2?'Unter welchem Künstler/Album einsortieren?':'Name des Ordners für diese '+loose.length+' Titel:',def);
    if(n===null)return;
    const sub=n.split('/').map(clean).filter(Boolean).join('/')||'Neuer Ordner';
    for(const x of loose)x.r=sub+'/'+x.r;
  }
  if(!running)stats={done:0,total:0,bytes:0,sent:0,errs:[]};
  for(const x of list){x.dest=join(target,x.r.split('/').map(clean).join('/'));queue.push(x);stats.total++;stats.bytes+=x.f.size}
  if(!running)run();
}
function showQ(){
  $('q').style.display='block';
  $('qT').textContent=running?'Hochladen '+(stats.done+1)+' von '+stats.total:'Fertig';
  $('qX').textContent=running?'Abbrechen':'Schließen';
  $('qB').style.width=(100*stats.sent/Math.max(1,stats.bytes)).toFixed(1)+'%';
  $('qE').innerHTML=stats.errs.map(esc).join('<br>');
}
window.addEventListener('beforeunload',e=>{if(running){e.preventDefault();e.returnValue=''}});
$('qX').onclick=()=>{if(running){cancel=true;if(xhr)xhr.abort()}else $('q').style.display='none'};
async function run(){
  running=true;cancel=false;const t0=Date.now();let base=0;
  while(queue.length&&!cancel){
    const x=queue.shift();
    $('qF').textContent=x.dest.split('/').slice(-2).join('/');showQ();
    const ok=await new Promise(res=>{
      xhr=new XMLHttpRequest();
      xhr.open('POST','/api/upload?'+q({path:x.dest}));
      xhr.upload.onprogress=e=>{stats.sent=base+e.loaded;const sec=(Date.now()-t0)/1000,sp=stats.sent/Math.max(.1,sec);
        $('qS').textContent=size(sp)+'/s · noch etwa '+Math.ceil((stats.bytes-stats.sent)/Math.max(1,sp)/60)+' min';showQ()};
      xhr.onload=()=>{let j={};try{j=JSON.parse(xhr.responseText)}catch(e){}
        if(xhr.status==200&&j.ok!==false)res(true);else{stats.errs.push(x.r+': '+(j.error||'Fehler '+xhr.status));res(false)}};
      xhr.onerror=()=>{stats.errs.push(x.r+': Verbindung unterbrochen');res(false)};
      xhr.onabort=()=>res(false);
      const fd=new FormData();fd.append('file',x.f,'datei');xhr.send(fd)});
    base+=x.f.size;stats.sent=base;stats.done++;
  }
  running=false;xhr=null;
  const n=stats.done-stats.errs.length;
  $('qF').textContent=cancel?'Abgebrochen':n+' Datei(en) übertragen';
  $('qS').textContent='Der Player liest die neuen Titel gleich ein (sobald die Musik pausiert ist).';
  showQ();
  queue=[];
  load();info();
}
$('pX').onclick=()=>{$('au').pause();$('player').style.display='none'};

(async()=>{await resolveDirs();path=dirs[cat.id];drawCats();load();info();setInterval(info,15000);
  for(const c of CATS){if(c==cat)continue;api('/api/list?'+q({path:dirs[c.id]})).then(j=>{const s=$('cs_'+c.id),d=j.items.filter(i=>i.d).length,f=j.items.length-d;if(s)s.textContent=d?d+' Ordner':f?f+' Dateien':'leer'}).catch(()=>{const s=$('cs_'+c.id);if(s)s.textContent='leer'})}
})();
</script></body></html>)HTML";
