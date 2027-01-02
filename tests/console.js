// Run the embedded client offline with deterministic API fixtures.
const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict')
const page=fs.readFileSync(__dirname+'/../main/console.html','utf8')
function element(){
 return {children:[],style:{},textContent:'',append(...nodes){this.children.push(...nodes)},
 replaceChildren(){this.children=[]},querySelector(){return element()},
 set innerHTML(x){this.children=[element(),element()];this.firstChild=this.children[0]}}
}
const nodes=Object.fromEntries([...page.matchAll(/id="(\w+)"/g)].map(m=>[m[1],element()]))
const document={getElementById:id=>nodes[id],createElement:element,querySelectorAll:()=>[]}
let requests=[]
const world={document,setInterval(){},setTimeout(fn,n){if(n==260)fn()},clearTimeout,AbortController,
 async fetch(url,opt){
  assert.equal(opt.headers['X-Box'],'1')
  requests.push([url,opt.body])
  return {ok:true,status:opt.body?202:200,text:async()=>opt.body?'11':'MOCK OK'}
 }}
const code=page.split('<script>')[1].split('</script>')[0].trim()
assert(code.endsWith('poll()'))
vm.runInNewContext(code.slice(0,-6),world)
const s={mock:true,model:'SIM-COMBI',valid:true,age:0,state:'OFF',temp:5,mv:12600,seconds:0,remaining:1800,
 codes:[],errors:0,fault:'NONE',locked:false,csq:99,flame:false}
world.draw(s)
assert.match(nodes.badge.textContent,/MOCK/)
assert.equal(nodes.start.disabled,false)
assert.equal(nodes.meters.children.length,3)
world.draw({...s,mock:false,model:'EUCD',state:'HEAT',fault:'0x83',codes:[131,132,255],errors:3})
assert.equal(nodes.sim.hidden,true)
assert.match(nodes.faults.textContent,/Потеря пламени/)
assert.match(nodes.faults.textContent,/Низкое напряжение/)
assert.match(nodes.faults.textContent,/0xFF/)
world.draw({...s,valid:false})
assert.equal(nodes.start.disabled,true)
;(async()=>{
 await world.run('status')
 await world.run('50 05',true)
 assert.deepEqual(requests,[['/cmd','STATUS'],['/result?id=11',undefined],['/wbus','50 05'],['/result?id=11',undefined]])
 assert.match(nodes.wire.textContent,/MOCK OK/)
 world.fetch=async (url,opt)=>{
  assert.equal(opt.headers['X-Box'],'1')
  return {ok:true,status:200,text:async()=>url==='/firmware'?'EUCD-ota.2 ota_1 ready OTA':'12 WBUS ECHO F4'}
 }
 await world.service()
 assert.equal(nodes.upgrade.hidden,false)
 assert.match(nodes.stream.textContent,/WBUS ECHO/)
 const bin={name:'webasto.bin',size:1253840}
 nodes.image.files=[bin]
 world.confirm=()=>true
 world.XMLHttpRequest=class {
  constructor(){this.upload={};this.headers={}}
  open(method,url){assert.equal(method,'POST');assert.equal(url,'/ota')}
  setRequestHeader(k,v){this.headers[k]=v}
  send(body){
   assert.equal(body,bin)
   assert.deepEqual(this.headers,{'X-Box':'1','Content-Type':'application/octet-stream'})
   this.status=202
   this.onloadend()
  }
 }
 nodes.upgrade.onsubmit({preventDefault(){}})
 assert.match(nodes.outcome.textContent,/Файл принят/)
 console.log('PASS: live logs, OTA upload headers and reboot notice')
 console.log('PASS: offline console, faults, stale state, commands and W-Bus tickets')
})()
