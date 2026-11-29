const $ = id => document.getElementById(id);
const lanes = [
  [1, 'Cảm biến', 'P3', '#68e6a5'],
  [2, 'Điều khiển', 'P2', '#6cbeff'],
  [3, 'Động cơ', 'P1', '#ffc970'],
  [4, 'Tải nền', 'P0', '#d59aff'],
  [0, 'Nhàn rỗi', 'Idle', '#8397a9'],
];
const metrics = [
  ['CPU bận', '%', 'Tỷ lệ thời gian CPU chạy task ngoài Idle trong lượt đo. Dùng để xem tải nền chiếm CPU đến mức nào.', d => d.cpu],
  ['Phản hồi lệnh', 'µs', 'Từ lúc cảm biến ghi HELLO đến lúc động cơ ghi APPLY. Cho biết ba task phối hợp nhanh tới đâu sau khi đã nhận lệnh.', d => d.latency],
  ['Độ lệch chu kỳ', 'µs', 'Sai lệch lớn nhất của khoảng cách giữa hai lần lấy mẫu so với chu kỳ 1 ms. Số càng nhỏ thì nhịp lấy mẫu của lượt đo càng đều.', d => d.jitter],
  ['Đổi ngữ cảnh', 'µs', 'Trung vị thời gian giữa hai mốc đo của PendSV. Cho biết chi phí điển hình để nhân chuyển giữa các task.', d => d.switch],
];
let trace, low = 0, high = 1, frame = 0;
const range = $('seek');
const format = new Intl.NumberFormat('vi-VN',{maximumFractionDigits:2});
for (const [i, [name, unit, description]] of metrics.entries()) {
  const card = document.createElement('div');
  card.className = 'metric';
  card.innerHTML = `<details><summary aria-label="Giải thích ${name}">?</summary><p>${description}</p></details><span>${name}</span><b id="metric-${i}">—</b><small>${unit}</small>`;
  $('metrics').append(card);
}
function stopPlayback() {
  cancelAnimationFrame(frame);
  frame = 0;
  $('play').textContent = '▶ Phát chậm';
}
let playhead = 0;
let playbackLength = 0;
let waveStart = 0;
let segments = [];
const clamp = value => Math.min(1, Math.max(0, value));

function preparePlayback() {
  segments = [];
  playbackLength = 0;
  if (!trace) return;
  const apply = trace.marks[2];
  const motorSpan = trace.spans.find(([a,b,id]) => id === 3 && a <= apply && apply < b);
  const motorEnd = Math.min(high, motorSpan?.[1] ?? apply);
  const boundaries = [low, ...trace.marks, motorEnd, high];
  const durations = [550, 520, 560, 650, 800];
  waveStart = 0;
  for (let i=0; i<durations.length; i++) {
    if (i === 3) waveStart = playbackLength;
    const from = boundaries[i], to = boundaries[i+1];
    if (to <= from) continue;
    segments.push({from,to,start:playbackLength,duration:durations[i]});
    playbackLength += durations[i];
  }
}

function present(elapsed) {
  playhead = elapsed;
  if (!trace || !segments.length) {
    $('bot').dataset.phase = 'ready';
    $('bot').style.removeProperty('--wave-angle');
    $('timeline').style.setProperty('--cursor','0%');
    $('axis').textContent = 'Chờ trace QEMU';
    range.value = 0;
    return;
  }
  const segment = segments.find(part => elapsed < part.start+part.duration) ?? segments.at(-1);
  const progress = clamp((elapsed-segment.start)/segment.duration);
  const time = segment.from+(segment.to-segment.from)*progress;
  const [hello, decision, apply] = trace.marks;
  const ended = elapsed >= playbackLength;
  const ratio = clamp((time-low)/(high-low));
  range.value = Math.round(ratio*1000);
  $('timeline').style.setProperty('--cursor', ratio*100+'%');
  const current = ended ? null : trace.spans.find(([a,b]) => a<=time && time<b);
  $('timeline').querySelectorAll('.lane').forEach(row => row.classList.toggle('active', current?.[2] === Number(row.dataset.task)));
  $('axis').textContent = `${format.format((time-hello)/1000)} ms so với HELLO`;

  const wave = clamp((elapsed-waveStart)/Math.max(1,playbackLength-waveStart));
  const phase = ended ? 'ready' : time < hello ? 'waiting' :
    time < decision ? 'listening' : time < apply ? 'thinking' : current?.[2] === 0 && wave > .78 ? 'resting' : 'waving';
  const robot = $('bot');
  robot.dataset.phase = phase;
  const ease = value => (1-Math.cos(Math.PI*clamp(value)))/2;
  const lift = ease(wave/.23) * ease((1-wave)/.25);
  const angle = -20 + lift*(-105 + 21*Math.sin(5*Math.PI*wave));
  robot.style.setProperty('--wave-angle', angle+'deg');
  const status = {waiting:'Chờ tín hiệu', listening:'Nhận Hello', thinking:'Đang điều khiển', waving:'Đang vẫy tay', resting:'Đang hạ tay', ready:'Đã chào'};
  const detail = {waiting:'Đang phát lại trace QEMU.', listening:'Cảm biến đã ghi HELLO.', thinking:'Bộ điều khiển đã ghi DECISION.', waving:'Động cơ đã ghi APPLY.', resting:'Lệnh đã hoàn thành.', ready:'Đã phát hết trace. Robot trở về tư thế nghỉ.'};
  const label = current?.[2] === 0 ? 'CPU nhàn rỗi' : current?.[2] === 4 ? 'Tải nền đang chạy' : '';
  $('status').textContent = status[phase];
  const message = detail[phase] + (label ? ' '+label+'.' : '');
  if ($('note').textContent !== message) $('note').textContent = message;
}

function startPlayback(restart = false) {
  if (!trace || !segments.length) return;
  if (restart || playhead >= playbackLength) present(0);
  const start = performance.now()-playhead;
  $('play').textContent='Ⅱ Tạm dừng';
  const advance = now => {
    present(Math.min(playbackLength,now-start));
    if (playhead < playbackLength) frame = requestAnimationFrame(advance);
    else stopPlayback();
  };
  frame = requestAnimationFrame(advance);
}
function render() {
  stopPlayback();
  const [hello, decision, apply] = trace?.marks ?? [0,0,0];
  const start = trace?.spans[0][0] ?? 0, end = trace?.spans.at(-1)[1] ?? 1;
  const sensorRun = trace?.spans.find(([a,b,id]) => id === 1 && a <= hello && hello < b);
  const nextPoll = trace?.spans.find(([a,,id]) => a > apply && id >= 1 && id <= 3);
  low = Math.max(start, (sensorRun?.[0] ?? hello)-250);
  high = Math.min(end, apply+1500, nextPoll?.[0] ?? end);
  const position = time => 100*(time-low)/Math.max(1,high-low);
  $('timeline').replaceChildren();
  for (const [id,label,priority,color] of lanes) {
    if (id === 4 && !(trace
      ? trace.spans.some(([a,b,task]) => task === 4 && a < high && b > low)
      : $('load').checked)) continue;
    const row = document.createElement('div');
    row.className='lane';
    row.dataset.task=id;
    row.style.setProperty('--color',color);
    row.innerHTML=`<span><i></i>${label}<small>${priority}</small></span><div class="track"></div>`;
    const track=row.lastChild;
    const marker = trace && [null,hello,decision,apply][id];
    for (const [a,b,task] of trace?.spans ?? []) {
      if(task!==id || b<=low || a>=high) continue;
      const relevant=marker!=null && a<=marker && b>=marker;
      if(id>=1 && id<=3 && !relevant) continue;
      const block=document.createElement('i');
      block.className='bar'+(relevant?' relevant':'');
      block.style.left=position(Math.max(a,low))+'%';
      block.style.width=(position(Math.min(b,high))-position(Math.max(a,low)))+'%';
      block.title=`${b-a} µs giữa hai lần RUN`;
      track.append(block);
    }
    if(marker!=null){
      const pin=document.createElement('span');
      pin.className='pin';
      pin.style.left=position(marker)+'%';
      pin.title=`${['','HELLO','DECISION','APPLY'][id]} tại ${marker} µs`;
      pin.setAttribute('aria-label',pin.title);
      track.append(pin);
    }
    if(trace)track.append(Object.assign(document.createElement('div'),{className:'cursor'}));
    $('timeline').append(row);
  }
  for (const [i, [,,,value]] of metrics.entries()) $('metric-'+i).textContent=trace?format.format(value(trace)):'—';
  $('stages').textContent=trace?`HELLO 0 → DECISION +${decision-hello} → APPLY +${apply-hello} µs`:'Cảm biến → Điều khiển → Động cơ';
  range.disabled=$('play').disabled=!trace;
  preparePlayback();
  present(0);
}
function loadTrace(data) { trace=data; render(); }
function clearTrace() { trace=undefined; render(); }
range.oninput = () => {
  stopPlayback();
  if (!segments.length) return;
  const stamp = low+(Number(range.value)/1000)*(high-low);
  const part = segments.find(segment => stamp < segment.to) ?? segments.at(-1);
  present(part.start+part.duration*clamp((stamp-part.from)/(part.to-part.from)));
};
$('play').onclick = () => {
  if (frame) stopPlayback();
  else startPlayback();
};
clearTrace();
let busy=false;
function lock(value){busy=value;for(const id of ['load','manual','mic'])$(id).disabled=value}
async function hello() {
  lock(true);
  clearTrace();
  $('status').textContent='Đang xử lý';
  $('note').textContent='Đang chờ trace từ QEMU…';
  try {
    const response = await fetch('/hello/'+Number($('load').checked),{method:'POST'});
    const data = await response.json();
    if (!response.ok) throw Error(data.error || 'QEMU bận');
    loadTrace(data);
    startPlayback(true);
  } catch(error) {
    $('status').textContent='Lỗi';
    $('note').textContent=error.message;
  } finally {
    lock(false);
  }
}
$('manual').onclick=hello;$('load').onchange=()=>{clearTrace();$('status').textContent='Sẵn sàng';$('note').textContent='Gửi Hello để đo chế độ vừa chọn.'};
$('mic').onclick=async()=>{let R=window.SpeechRecognition||window.webkitSpeechRecognition;if(!R){$('note').textContent='Trình duyệt thiếu nhận diện giọng nói. Dùng Gửi Hello.';return}lock(true);let stream,ctx,frame,accepted=false;const rec=new R();rec.lang='en-US';function stop(){cancelAnimationFrame(frame);stream?.getTracks().forEach(t=>t.stop());ctx?.close();if(!accepted)lock(false)}
try{stream=await navigator.mediaDevices.getUserMedia({audio:true});ctx=new AudioContext();let analyser=ctx.createAnalyser();ctx.createMediaStreamSource(stream).connect(analyser);let buf=new Uint8Array(256),c=$('wave').getContext('2d');function draw(){analyser.getByteTimeDomainData(buf);c.clearRect(0,0,300,150);c.strokeStyle='#62e3a2';c.beginPath();buf.forEach((v,i)=>c.lineTo(i*300/255,v*150/256));c.stroke();frame=requestAnimationFrame(draw)}draw();$('note').textContent='Đang nghe. Hãy nói “Hello”.';rec.onresult=e=>{let phrase=e.results[0][0].transcript;accepted=/\bhello\b/i.test(phrase);if(accepted)hello();else $('note').textContent='Đã nghe: '+phrase};rec.onerror=e=>$('note').textContent='Micro: '+e.error+'. Có thể dùng Gửi Hello.';rec.onend=stop;rec.start()}catch(e){stop();$('note').textContent=e.message}}
