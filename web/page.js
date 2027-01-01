// Lends the browser's decoders, sound and page to moqy, which is C: see moqy_web.c. moq5's own
// browser adapter carries the session over WebTransport. Nothing is decided here.
import createMoqy from './moqy.js';

const form = document.getElementById('form');
const status = document.getElementById('status');
const tracks = document.getElementById('tracks');
const stop = document.getElementById('stop');
const waveform = document.getElementById('waveform');
const picture = document.getElementById('picture');
const wave = document.getElementById('wave');

/** The sound card. It comes with the first click, as browsers want. */
let card = null;
/** The blocks of sound that the card has yet to finish. */
const blocks = new Set();
/** The open decoders, by moqy's number for them. */
const decoders = new Map();
let timer = 0;

/** Calls `use` with `bytes` lent to moqy. */
function lend(bytes, use) {
  const at = moqy._malloc(bytes.byteLength) >>> 0;
  if (at === 0) return;
  moqy.HEAPU8.set(new Uint8Array(bytes.buffer, bytes.byteOffset, bytes.byteLength), at);
  use(at);
  moqy._free(at);
}

function broke(id, error) {
  // Later, because this must not call back before it returns to moqy.
  queueMicrotask(() => {
    if (decoders.has(id)) moqy.ccall('moqy_web_broke', null, ['number', 'string'], [id, error?.message ?? String(error)]);
  });
}

function open(id, decoder, settings) {
  decoders.set(id, decoder);
  try {
    decoder.configure(settings);
  } catch (e) {
    broke(id, e);
  }
}

/** The formats that start with the brightness of each pixel, one byte each. */
const PLANAR = /^(I420|I422|I444|NV12)A?$/;

/** Gives moqy a decoded picture. */
async function show(id, frame) {
  try {
    if (!decoders.has(id)) return;
    const { width, height } = frame.visibleRect;
    let pixels, stride, step;
    if (PLANAR.test(frame.format)) {
      const all = new Uint8Array(frame.allocationSize());
      const [plane] = await frame.copyTo(all);
      pixels = all.subarray(plane.offset, plane.offset + plane.stride * height);
      [stride, step] = [plane.stride, 1];
    } else {
      const context = new OffscreenCanvas(width, height).getContext('2d', { willReadFrequently: true });
      context.drawImage(frame, 0, 0, width, height);
      pixels = context.getImageData(0, 0, width, height).data;
      [stride, step] = [width * 4, 4];
    }
    const aspect = frame.displayWidth / frame.displayHeight;
    lend(pixels, (at) => moqy._moqy_web_picture(id, frame.timestamp / 1000, width, height, stride, step, aspect, at));
  } finally {
    frame.close();
  }
}

/** Gives moqy decoded sound. */
function hear(id, data) {
  try {
    const { numberOfFrames: frames, numberOfChannels: channels, sampleRate, timestamp } = data;
    const samples = new Float32Array(frames * channels);
    for (let i = 0; i < channels; i++) data.copyTo(samples.subarray(i * frames, (i + 1) * frames), { planeIndex: i, format: 'f32-planar' });
    lend(samples, (at) => moqy._moqy_web_sound(id, timestamp / 1000, sampleRate, channels, frames, at));
  } catch (e) {
    broke(id, e);
  } finally {
    data.close();
  }
}

/** What moqy calls. */
const page = {
  say(what, bad) {
    status.textContent = what;
    status.classList.toggle('bad', bad);
  },
  track(what) {
    const item = document.createElement('li');
    item.textContent = what;
    tracks.append(item);
  },
  openVideo(id, codec, config) {
    if (!('VideoDecoder' in window)) return broke(id, decoders.set(id, null) && 'it has no WebCodecs');
    let shown = Promise.resolve();
    const decoder = new VideoDecoder({
      // One after the other, as copying takes a while and must not change their order.
      output: (frame) => { shown = shown.then(() => show(id, frame)).catch((e) => broke(id, e)); },
      error: (e) => broke(id, e),
    });
    open(id, decoder, { codec, optimizeForLatency: true, ...(config.length > 0 && { description: config }) });
  },
  openAudio(id, codec, sampleRate, numberOfChannels, config) {
    if (!('AudioDecoder' in window)) return broke(id, decoders.set(id, null) && 'it has no WebCodecs');
    const decoder = new AudioDecoder({ output: (data) => hear(id, data), error: (e) => broke(id, e) });
    open(id, decoder, { codec, sampleRate, numberOfChannels, ...(config.length > 0 && { description: config }) });
  },
  closeDecoder(id) {
    const decoder = decoders.get(id);
    decoders.delete(id);
    if (decoder && decoder.state !== 'closed') decoder.close();
  },
  decode(id, timestamp, key, data) {
    const decoder = decoders.get(id);
    if (decoder?.state !== 'configured') return 0; // It broke, and has said so.
    const Chunk = decoder instanceof AudioDecoder ? EncodedAudioChunk : EncodedVideoChunk;
    try {
      decoder.decode(new Chunk({ type: key ? 'key' : 'delta', timestamp, data }));
    } catch (e) {
      broke(id, e);
    }
    return decoder.decodeQueueSize;
  },
  cardClock: () => (card?.state === 'running' ? card.currentTime * 1000 : -1),
  cardDelay: () => (card?.outputLatency || card?.baseLatency || 0) * 1000,
  play(at, rate, channels, frames, samples) {
    const buffer = card.createBuffer(channels, frames, rate);
    for (let i = 0; i < channels; i++) buffer.copyToChannel(moqy.HEAPF32.subarray(samples / 4 + i * frames, samples / 4 + (i + 1) * frames), i);
    const block = new AudioBufferSourceNode(card, { buffer });
    block.connect(card.destination);
    block.onended = () => blocks.delete(block);
    blocks.add(block);
    block.start(at / 1000);
  },
  hush() {
    for (const block of blocks) block.stop();
    blocks.clear();
  },
  draw(text, sound) {
    picture.textContent = text;
    wave.textContent = sound;
  },
};

/** Gets the sound card going. Browsers allow that only for a click. */
function openCard() {
  try {
    card ??= new AudioContext({ sampleRate: 48000 });
    card.resume().catch(() => {});
  } catch {} // Then `cardClock` says that there is none.
}

/** Tells moqy how many characters the picture has room for, and their shape. */
function measure() {
  const ruler = document.createElement('span');
  ruler.textContent = '#'.repeat(100);
  wave.append(ruler);
  const wide = ruler.getBoundingClientRect().width / 100;
  ruler.remove();
  const high = parseFloat(getComputedStyle(picture).lineHeight);
  moqy._moqy_web_resize(Math.floor(picture.clientWidth / wide), Math.floor((innerHeight * 0.85) / high), wide / high);
}

function over() {
  clearInterval(timer);
  stop.disabled = true;
}

function tick() {
  try {
    if (!moqy._moqy_web_tick()) over();
  } catch (e) {
    // After a trap it takes no more calls.
    over();
    for (const id of [...decoders.keys()]) page.closeDecoder(id);
    page.hush();
    page.say('The player broke down. Reload the page to try again', true);
    throw e;
  }
}

const moqy = await createMoqy({ page }).catch((e) => {
  page.say(`The player did not load: ${e?.message ?? e}`, true);
  throw e;
});
document.getElementById('version').textContent = moqy.UTF8ToString(moqy._moqy_web_version());

const given = new URLSearchParams(location.search);
for (const name of ['url', 'namespace']) form.elements[name].value = given.get(name) ?? '';

form.addEventListener('submit', (event) => {
  event.preventDefault();
  const url = form.elements.url.value;
  const namespace = form.elements.namespace.value;
  history.replaceState(null, '', `?${new URLSearchParams({ url, namespace })}`);
  over();
  for (const part of [tracks, picture, wave]) part.replaceChildren();
  openCard();
  if (!moqy.ccall('moqy_web_start', 'number', ['string', 'string', 'number'], [url, namespace, waveform.checked ? 1 : 0])) return;
  measure();
  stop.disabled = false;
  timer = setInterval(tick, 10);
});

stop.addEventListener('click', () => {
  over();
  moqy._moqy_web_stop();
});

waveform.addEventListener('change', () => moqy._moqy_web_waveform(waveform.checked ? 1 : 0));
addEventListener('resize', measure);
