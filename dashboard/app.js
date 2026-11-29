(() => {
  "use strict";
  function init() {
    const data = window.ROBOT_DATA;
    const el = id => document.getElementById(id);
    const controls = ["scenario","run","summary","chart","events","metrics","play","cursor","readout","provenance"];
    if (controls.some(id => !el(id))) return;
    const missing = "Chưa có dữ liệu";
    if (!data || !Array.isArray(data.runs) || !data.runs.length) {
      el("summary").textContent = "Chưa có lượt QEMU để hiển thị.";
      for (const id of ["scenario","run","play","cursor"]) el(id).disabled = true;
      return;
    }
    const nf = new Intl.NumberFormat("vi-VN",{maximumFractionDigits:3});
    const fmt = value => typeof value === "number" && Number.isFinite(value) ? nf.format(value) : (value ?? missing);
    const unit = x => x === "us" ? "µs" : (x || "");
    const repr = value => {
      if (value === undefined || value === null) return missing;
      if (Array.isArray(value)) return value.map(repr).join(" · ");
      if (typeof value === "object") return Object.entries(value).map(([k,v]) => k+" "+repr(v)).join(" · ");
      return String(fmt(value));
    };
    const make = (type, str, parent) => {
      const node = document.createElement(type);
      if (str !== null) node.textContent = str;
      if (parent) parent.append(node);
      return node;
    };
    const option = (select, value, label) => {
      const node = make("option",label,select);
      node.value = value;
    };
    const svgNS = "http://www.w3.org/2000/svg";
    const draw = (type, attrs, parent, label) => {
      const n = document.createElementNS(svgNS,type);
      for (const [key,v] of Object.entries(attrs)) n.setAttribute(key,v);
      if (label !== undefined) n.textContent = label;
      parent.append(n);
      return n;
    };
    const palette = ["#617b83","#00806a","#4368af","#ae5924","#845790","#5e7929"];
    let events=[], selected, begin=0, end=0, point=0, raf=0, marker, lastIndex=-2;
    let startX, plotWidth;
    const chartX = us => startX+(us-begin)*plotWidth/Math.max(1,end-begin);
    function chart() {
      const host=el("chart"); host.replaceChildren(); marker=null;
      const runs=events.filter(e=>e.event==="RUN");
      if (!runs.length) { host.textContent="Chưa có sự kiện RUN trong lượt này."; return; }
      make("p","Mỗi thanh bắt đầu tại RUN của task và kéo đến RUN kế tiếp, gồm cả thời gian xử lý ngắt và chuyển ngữ cảnh. Thanh cuối dừng ở timestamp cuối của trace.",host);
      const ids=[...new Set(runs.map(e=>e.task))].sort((a,b)=>a-b);
      const W=840, H=50+ids.length*36;
      startX=80; plotWidth=W-startX-70;
      const svg=draw("svg",{viewBox:"0 0 "+W+" "+H,width:"100%",role:"img","aria-label":"Khoảng giữa hai lần dispatch RUN theo timestamp guest (µs)"},host);
      const row=id=>23+ids.indexOf(id)*36;
      ids.forEach(id=>{
        const y=row(id);
        draw("text",{x:startX-10,y:y+4,"text-anchor":"end",fill:"currentColor","font-size":13},svg,id===0?"Idle · T0":"Task "+id);
        draw("rect",{x:startX,y:y-9,width:plotWidth,height:18,rx:3,fill:"#a1aeb3",opacity:.17},svg);
      });
      // The next dispatch closes the observed slice. Clip the final slice to the trace end.
      runs.forEach((r,i)=>{
        const stop=runs[i+1]?.us??end;
        if(stop<=r.us) return;
        const block=draw("rect",{x:chartX(r.us),y:row(r.task)-8,width:chartX(stop)-chartX(r.us),height:16,fill:palette[ids.indexOf(r.task)%palette.length]},svg);
        draw("title",{},block,"Task "+r.task+" · "+fmt(r.us)+"–"+fmt(stop)+" µs");
      });
      for(let i=0;i<=4;i++){
        const us=begin+(end-begin)*i/4, x=chartX(us);
        draw("text",{x,y:H-6,"text-anchor":"middle",fill:"currentColor","font-size":11},svg,fmt(Math.round(us))+" µs");
      }
      marker=draw("line",{x1:startX,x2:startX,y1:5,y2:H-27,stroke:"currentColor","stroke-width":2},svg);
    }
    function metrics(m) {
      const host=el("metrics"); host.replaceChildren();
      function card(title,value,detail){
        const section=make("article",null,host); section.className="metric";
        make("h3",title,section);make("strong",value,section);make("small",detail,section);
      }
      function dist(label,obj,extra){
        const has=obj && obj.median!=null;
        const suffix=obj?" "+unit(obj.unit):"";
        card(label,has?fmt(obj.median)+suffix:missing,has?
          "Trung vị · n = "+fmt(obj.n)+" · Min "+fmt(obj.min)+suffix+" · Max "+fmt(obj.max)+suffix+(extra||""):"Không có mẫu hợp lệ.");
      }
      dist("Chuyển ngữ cảnh",m.switch_us);
      dist("READY → RUN",m.ready_to_run_us);
      const jitter=m.release_jitter_us;
      dist("Jitter thực thi · thời gian mỗi job",m.execution_us,(m.execution_span_us!=null?" · Max − min "+fmt(m.execution_span_us)+" µs":"")+(jitter?.median!=null?" · Release jitter (trung vị) "+fmt(jitter.median)+" "+unit(jitter.unit):""));
      const cpu=m.cpu;
      card("CPU",cpu?.value!=null?fmt(cpu.value)+" "+unit(cpu.unit):missing,"Cửa sổ đo "+(cpu?.window_us!=null?fmt(cpu.window_us)+" µs":missing));
      const mem=m.memory;
      card("Bộ nhớ",mem?.flash!=null?repr(mem.flash)+" "+unit(mem.unit)+" flash":missing,"RAM tĩnh "+repr(mem?.static_ram)+" "+unit(mem?.unit)+" · Stack high-water "+(mem?.stack_high_water?Object.entries(mem.stack_high_water).map(([id,bytes])=>"T"+id+" = "+fmt(bytes)+" B").join(", "):missing));
      const d=m.deadline_miss;
      card("Trễ deadline",d?.value!=null?fmt(d.value)+" "+unit(d.unit):missing,d?.n!=null?"Quá hạn "+repr(d.missed)+" / "+repr(d.n)+" release đã đến hạn.":"Chưa có phép đo deadline.");
    }
    function eventTable(i) {
      const host=el("events"); host.replaceChildren();
      if(i<0){host.textContent="Chưa có sự kiện tại vị trí này.";return;}
      const table=make("table",null,host);
      const header=make("tr",null,make("thead",null,table));
      ["Guest (µs)","Sự kiện","Task","Giá trị"].forEach(k=>make("th",k,header));
      const body=make("tbody",null,table);
      for(let n=Math.max(0,i-11);n<=i;n++){
        const e=events[n], tr=make("tr",null,body);
        [fmt(e.us),e.event,e.task<0?"—":repr(e.task),repr(e.value)].forEach(v=>make("td",v,tr));
      }
    }
    function position(us){
      point=Math.max(begin,Math.min(end,Math.round(us)));
      el("cursor").value=point;
      if(marker){marker.setAttribute("x1",chartX(point));marker.setAttribute("x2",chartX(point));}
      let lo=0,hi=events.length;
      while(lo<hi){const mid=(lo+hi)>>1;if(events[mid].us<=point)lo=mid+1;else hi=mid;}
      el("readout").textContent=fmt(point)+" µs · "+lo+"/"+events.length+" sự kiện";
      if(lo-1!==lastIndex){eventTable(lo-1);lastIndex=lo-1;}
    }
    function stop(){if(raf)cancelAnimationFrame(raf);raf=0;el("play").textContent="Phát lại";el("play").setAttribute("aria-pressed","false");}
    function load(){
      stop();
      selected=data.runs.find(r=>String(r.id)===el("run").value);
      if(!selected)return;
      events=(selected.events||[]).filter(e=>Number.isFinite(e.us)).slice().sort((a,b)=>a.us-b.us);
      begin=events[0]?.us??0;end=events[events.length-1]?.us??0;lastIndex=-2;
      el("cursor").min=begin;el("cursor").max=end;el("cursor").step=1;
      el("cursor").disabled=el("play").disabled=end<=begin;
      el("summary").textContent=selected.scenario+" · Lượt "+selected.run+" · "+(selected.status??missing)+" · "+fmt(events.length)+" sự kiện · "+fmt(end-begin)+" µs · Trace mất "+repr(selected.metrics?.trace?.lost)+" · Overhead trung bình "+repr(selected.metrics?.trace?.overhead_mean_us)+" µs";
      chart();metrics(selected.metrics||{});position(end);
    }
    function scenario(){
      const select=el("run");select.replaceChildren();
      data.runs.filter(r=>r.scenario===el("scenario").value).forEach(r=>option(select,r.id,"Lượt "+r.run));
      load();
    }
    const select=el("scenario");select.replaceChildren();
    [...new Set(data.runs.map(r=>r.scenario))].forEach(s=>option(select,s,s));
    select.addEventListener("change",scenario);el("run").addEventListener("change",load);
    el("cursor").addEventListener("input",()=>{stop();position(Number(el("cursor").value));});
    el("play").addEventListener("click",()=>{
      if(raf){stop();return;}
      if(point===end)position(begin);
      const from=point, started=performance.now();
      const duration=Math.max(1,end-begin);
      el("play").textContent="Tạm dừng";el("play").setAttribute("aria-pressed","true");
      const advance=t=>{
        position(from+duration*(t-started)/8000);
        if(point>=end)stop();else raf=requestAnimationFrame(advance);
      };
      raf=requestAnimationFrame(advance);
    });
    const versions=String(data.tools||"").split(/\r?\n/).filter(line=>/^(Linux |GNU Make |arm-none-eabi-gcc |GNU size |QEMU emulator version |Python |timeout )/.test(line));
    const provenance=el("provenance");
    for (const line of ["Commit "+repr(data.sha),"Archive "+repr(data.archive),"SHA-256 "+repr(data.archiveSha256),...versions]) make("div",line,provenance);
    scenario();
  }
  if(document.readyState==="loading") document.addEventListener("DOMContentLoaded",init);else init();
})();
