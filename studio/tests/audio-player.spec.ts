import { test, expect } from '@playwright/test';
import { readFileSync } from 'node:fs';
import ts from 'typescript';

function notePreview(engine: any, audio: any, status: (text: string) => void) {
  engine.releaseAudio ??= async () => {};
  audio.beginPreview ??= () => 1;
  const source = readFileSync(new URL('../src/main.ts', import.meta.url), 'utf8');
  const start = source.indexOf('async function previewNote(');
  const end = source.indexOf('\naudio.onTick', start);
  expect(start).toBeGreaterThan(0); expect(end).toBeGreaterThan(start);
  const compiled = ts.transpileModule(source.slice(start, end), {
    compilerOptions: { target: ts.ScriptTarget.ES2022 },
  }).outputText;
  return new Function('engine', 'audio', 'status', `${compiled};return previewNote`)(engine, audio, status);
}

test('note-preview render and decode rejections reach status without escaping', async () => {
  for (const failAt of ['render', 'decode']) {
    const messages: string[] = [], released: string[] = [];
    const preview = notePreview({canPlay: true, renderNote: async () => {
      if (failAt === 'render') throw Error('synthetic render failure');
      return 'synthetic.wav';
    }, releaseAudio: async (url: string) => { released.push(url); }
    }, {preview: async () => { throw Error('synthetic decode failure'); }}, text => messages.push(text));
    await expect(preview(0, 0)).resolves.toBeUndefined();
    expect(messages).toEqual([`Note preview failed: synthetic ${failAt} failure`]);
    expect(released).toEqual(failAt === 'decode' ? ['synthetic.wav'] : []);
  }
});

for (const scenario of ['release-during-decode', 'newer-decode-first', 'release-during-resume', 'transport-stop']) {
  test(`preview cancellation: ${scenario}`, async ({ page }) => {
    await page.goto('/');
    const result = await page.evaluate(async (scenario) => {
      const starts: number[] = [], decodes: Array<(buffer: any) => void> = [];
      let resume!: () => void;
      const ctx: any = {currentTime: 0, state: 'running', destination: {},
        decodeAudioData: () => new Promise(resolve => decodes.push(resolve)),
        resume: () => new Promise<void>(resolve => { resume = resolve; }),
        createBufferSource: () => ({buffer: null, connect() {}, disconnect() {}, stop() {},
          start() { starts.push((this.buffer as any).id); }}),
        createGain: () => ({connect() {}, disconnect() {},
          gain: {value: 1, setValueAtTime() {}, linearRampToValueAtTime() {}}})};
      (window as any).AudioContext = function() { return ctx; };
      window.fetch = async () => ({arrayBuffer: async () => new ArrayBuffer(0)}) as any;
      const {AudioPlayer} = await import('/src/audio.ts');
      const p = new AudioPlayer();
      const first = p.preview('first');
      while (decodes.length < 1) await Promise.resolve();
      if (scenario === 'newer-decode-first') {
        const second = p.preview('second');
        while (decodes.length < 2) await Promise.resolve();
        decodes[1]({id: 2, duration: 1}); await second;
        decodes[0]({id: 1, duration: 1}); await first;
      } else if (scenario === 'release-during-resume') {
        ctx.state = 'suspended'; decodes[0]({id: 1, duration: 1});
        while (!resume) await Promise.resolve();
        p.stopPreview(); resume(); await first;
      } else {
        if (scenario === 'transport-stop') p.stop(); else p.stopPreview();
        decodes[0]({id: 1, duration: 1}); await first;
      }
      p.stopPreview();
      return starts;
    }, scenario);
    expect(result).toEqual(scenario === 'newer-decode-first' ? [2] : []);
  });
}

for (const scenario of ['stop-load', 'reversed-loads', 'single-frame-loop']) {
  test(`song transport ordering: ${scenario}`, async ({ page }) => {
    await page.goto('/');
    const result = await page.evaluate(async scenario => {
      const decodes: Array<(value: any) => void> = [], frames = new Set<number>();
      let nextFrame = 0;
      const ctx: any = {currentTime: 0, state: 'running', destination: {},
        decodeAudioData: () => new Promise(resolve => decodes.push(resolve)),
        createBufferSource: () => ({connect() {}, disconnect() {}, stop() {}, start() {}})};
      (window as any).AudioContext = function() { return ctx; };
      window.fetch = async () => ({arrayBuffer: async () => new ArrayBuffer(0)}) as any;
      window.requestAnimationFrame = () => { frames.add(++nextFrame); return nextFrame; };
      window.cancelAnimationFrame = id => { frames.delete(id); };
      const {AudioPlayer} = await import('/src/audio.ts');
      const p = new AudioPlayer();
      const first = p.load('first');
      while (decodes.length < 1) await Promise.resolve();
      if (scenario === 'reversed-loads') {
        const second = p.load('second');
        while (decodes.length < 2) await Promise.resolve();
        decodes[1]({duration: 2}); await second;
        decodes[0]({duration: 1}); await first;
      } else if (scenario === 'stop-load') {
        p.stop(); decodes[0]({duration: 1}); await first;
      } else {
        decodes[0]({duration: 1}); await first;
        p.play(); p.play(); p.seek(.5);
      }
      const result = {duration: p.duration, frames: frames.size};
      p.stop(); return result;
    }, scenario);
    expect(result).toEqual(scenario === 'reversed-loads' ? {duration: 2, frames: 0} :
      scenario === 'stop-load' ? {duration: 0, frames: 0} : {duration: 1, frames: 1});
  });
}

for (const scenario of ['stop-before-render', 'edit-and-reversed-renders']) {
  test(`song render ordering: ${scenario}`, async () => {
    const source = readFileSync(new URL('../src/main.ts', import.meta.url), 'utf8');
    const start = source.indexOf('function cancelPendingPlayback()');
    const end = source.indexOf('async function previewNote(', start);
    expect(start).toBeGreaterThan(0); expect(end).toBeGreaterThan(start);
    const functions = ts.transpileModule(source.slice(start, end), {
      compilerOptions: {target: ts.ScriptTarget.ES2022},
    }).outputText;
    const invalidate = source.match(/function invalidateRender\(\) \{[^\n]+\}/)![0];
    const finishes: Array<(url: string) => void> = [], loaded: string[] = [], released: string[] = [];
    let generation = 0, plays = 0;
    const audio = {duration: 0, beginLoad: () => ++generation, cancelLoad: () => ++generation,
      isLoadCurrent: (token: number) => token === generation, stop() { ++generation; },
      load: async (url: string) => { loaded.push(url); }, setLoopPoints() {}, play() { ++plays; }};
    const engine = {canPlay: true, render: () => new Promise<string>(resolve => finishes.push(resolve)),
      releaseAudio: async (url: string) => { released.push(url); }};
    const harness = new Function('audio', 'engine', `
      let renderDirty=true,renderGen=0,playbackGen=0,playbackPending=false;
      const status=()=>{},songLoopTicks=()=>null,tickToSec=x=>x,songSeconds=()=>1,
        muteMask=()=>[],MAX_RENDER_SEC=900,$=()=>({textContent:''}),roll={setPlayhead(){}};
      async function consumeRenderedAudio(url,consume){try{await consume(url)}finally{await engine.releaseAudio(url)}}
      ${invalidate};${functions};return {startPlayback,stopPlayback,invalidateRender};
    `)(audio, engine);
    const first = harness.startPlayback();
    if (scenario === 'stop-before-render') {
      harness.stopPlayback(); finishes[0]('old.wav'); await first;
      expect(loaded).toEqual([]); expect(plays).toBe(0); expect(released).toEqual(['old.wav']);
    } else {
      harness.invalidateRender(); const second = harness.startPlayback();
      finishes[1]('new.wav'); await second; finishes[0]('old.wav'); await first;
      expect(loaded).toEqual(['new.wav']); expect(plays).toBe(1);
      expect(released).toEqual(['new.wav', 'old.wav']);
    }
  });
}

test('Pause preserves the current position during a pending mix render', () => {
  const source = readFileSync(new URL('../src/main.ts', import.meta.url), 'utf8');
  const start = source.indexOf('function togglePlay()');
  const end = source.indexOf('// ---- transport / toolbar', start);
  const compiled = ts.transpileModule(source.slice(start, end), {
    compilerOptions: {target: ts.ScriptTarget.ES2022},
  }).outputText;
  let pauses = 0, stops = 0, canceled = 0;
  const toggle = new Function('audio', 'cancelPendingPlayback', 'stopPlayback', `
    let playbackPending=true,pendingSeekSec=0;
    const $=()=>({textContent:''}),startPlayback=()=>{};
    ${compiled};return togglePlay;
  `)({isPlaying: true, pause: () => ++pauses}, () => ++canceled, () => ++stops);
  toggle(); expect({pauses, stops, canceled}).toEqual({pauses: 1, stops: 0, canceled: 1});
});

test('note-preview reserves cancellation identity before engine render and releases stale output', async () => {
  let finish!: (url: string) => void;
  const requests: any[] = [], released: string[] = [];
  const preview = notePreview({canPlay: true,
    renderNote: () => new Promise<string>(resolve => { finish = resolve; }),
    releaseAudio: async (url: string) => { released.push(url); }},
    {beginPreview: () => { requests.push('reserved'); return 7; },
      preview: async (url: string, token: number) => { requests.push([url, token]); }}, () => {});
  const pending = preview(0, 0);
  expect(requests).toEqual(['reserved']);
  finish('stale.wav'); await pending;
  expect(requests).toEqual(['reserved', ['stale.wav', 7]]);
  expect(released).toEqual(['stale.wav']);
});

test('note-preview awaits successful decode rather than abandoning its promise', async () => {
  let complete!: () => void, settled = false;
  const decode = new Promise<void>(resolve => { complete = resolve; });
  const messages: string[] = [], calls: string[] = [], released: string[] = [];
  const preview = notePreview({canPlay: true, renderNote: async () => 'synthetic.wav',
    releaseAudio: async (url: string) => { released.push(url); }},
    {preview: (url: string) => { calls.push(url); return decode; }}, text => messages.push(text));
  const pending = preview(0, 0).then(() => { settled = true; });
  await Promise.resolve(); await Promise.resolve();
  expect(calls).toEqual(['synthetic.wav']); expect(settled).toBe(false); expect(released).toEqual([]);
  complete(); await pending;
  expect(settled).toBe(true); expect(messages).toEqual([]); expect(released).toEqual(['synthetic.wav']);
});

test('transport scheduling, pause, seek, loop wrapping and natural end', async ({ page }) => {
  await page.goto('/');
  const result = await page.evaluate(async () => {
    const sources: any[] = [], ticks: number[] = [];
    let ended=0, raf: (()=>void) | null=null;
    const ctx: any = {currentTime:0,state:'running',outputLatency:0.1,destination:{},
      decodeAudioData:async()=>({duration:10}),
      createBufferSource:()=>{
        const source:any={connect(){},disconnect(){},stop(){this.stopped=true;},start(...args:any[]){this.startArgs=args;}};
        sources.push(source);return source;
      }};
    (window as any).AudioContext=function(){return ctx;};
    window.fetch=async()=>({arrayBuffer:async()=>new ArrayBuffer(0)}) as any;
    window.requestAnimationFrame=(cb:any)=>{raf=cb;return 1;};
    window.cancelAnimationFrame=()=>{raf=null;};
    const {AudioPlayer}=await import('/src/audio.ts');
    const p=new AudioPlayer();p.onTick=(t:number)=>ticks.push(t);p.onEnded=()=>ended++;
    await p.load('test.wav');p.play(2);
    const scheduled=sources[0].startArgs;
    ctx.currentTime=1.03;raf!();
    const heard=ticks.at(-1);p.pause();const paused=p.current;
    p.seek(99);const clamped=p.current;
    p.setLoopPoints(2,4);p.setLoop(true);p.play(3);
    ctx.currentTime=4.06;raf!();const loopTick=ticks.at(-1);
    p.pause();const pausedLoop=p.current;
    p.play();const resumeOffset=sources.at(-1).startArgs[1];
    p.setLoop(false);sources.at(-1).onended();
    const afterEnd={playing:p.isPlaying,current:p.current,ended};
    p.stop();
    return {scheduled,heard,paused,clamped,loopTick,pausedLoop,resumeOffset,afterEnd,lastTick:ticks.at(-1),
      loopStart:sources[1].loopStart,loopEnd:sources[1].loopEnd,stopped:sources[0].stopped};
  });
  expect(result.scheduled).toEqual([.03,2]);
  expect(result.heard).toBeCloseTo(2.9);
  expect(result.paused).toBeCloseTo(3);
  expect(result.clamped).toBe(10);
  expect(result.loopTick).toBeCloseTo(3.9);
  expect(result.pausedLoop).toBeCloseTo(2);
  expect(result.resumeOffset).toBeCloseTo(2);
  expect(result.afterEnd).toEqual({playing:false,current:0,ended:1});
  expect(result.lastTick).toBe(0);
  expect(result.loopStart).toBe(2);expect(result.loopEnd).toBe(4);expect(result.stopped).toBe(true);
});

test('real WebAudio decodes a WAV and replaces note previews', async ({ page }) => {
  await page.goto('/');
  const result = await page.evaluate(async () => {
    const {AudioPlayer}=await import('/src/audio.ts');
    const bytes=new ArrayBuffer(44+1600), d=new DataView(bytes);
    const text=(offset:number,s:string)=>[...s].forEach((c,i)=>d.setUint8(offset+i,c.charCodeAt(0)));
    text(0,'RIFF');d.setUint32(4,1636,true);text(8,'WAVE');text(12,'fmt ');
    d.setUint32(16,16,true);d.setUint16(20,1,true);d.setUint16(22,1,true);d.setUint32(24,8000,true);
    d.setUint32(28,16000,true);d.setUint16(32,2,true);d.setUint16(34,16,true);text(36,'data');d.setUint32(40,1600,true);
    for(let i=0;i<800;i++)d.setInt16(44+i*2,Math.sin(i*Math.PI*.11)*8000,true);
    const url=URL.createObjectURL(new Blob([bytes],{type:'audio/wav'}));
    const p=new AudioPlayer();await p.load(url);await p.preview(url);await p.preview(url);p.stopPreview();
    p.play();p.stop();URL.revokeObjectURL(url);
    return {duration:p.duration,playing:p.isPlaying};
  });
  expect(result.duration).toBeCloseTo(.1,2);expect(result.playing).toBe(false);
});
