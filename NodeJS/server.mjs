import { execFile } from 'node:child_process';
import { randomUUID } from 'node:crypto';
import { createServer } from 'node:http';
import { mkdir, readFile, rename, writeFile } from 'node:fs/promises';
import { createConnection, isIP } from 'node:net';
import { dirname, extname, join } from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';
import { fileURLToPath } from 'node:url';

const site = fileURLToPath(new URL('./site/', import.meta.url));
const snapshots = fileURLToPath(new URL('./snapshots/', import.meta.url));
const graphics = fileURLToPath(new URL('./graphics/', import.meta.url));
const panelDirectory = '/webserver/';
const panels = ['webserver/webserver.html', 'webdiagnostic.html'];
const pages = new Map();
const readSite = file => readFile(join(site, file), 'utf8');
const gpioSettingsPath = '/webserver/gpio-settings';
const dacPins = ['CLR', 'LDAC', 'SDI', 'CLK', 'SYNC'];
const panelPins = ['GPIO0', 'GPIO1', 'GPIO2'];
const adcPins = ['CONV', 'BUSY', 'SDI_ADC', 'SCK', 'SDO'];
const gpioWriteOrder = [...dacPins, ...panelPins, ...adcPins];
const gpioReadOrder = [...dacPins, ...adcPins, ...panelPins];
let gpioWritePending = false;
let digitizing = false;
const adcSampleCount = 1000;
const pendingDacWrites = new Set();
const pendingAdcMappings = new Set();
const pendingAdcWrites = new Set();
const settingsStreams = new Set();
const voltageStreams = new Set();
const voltageHistoryPath = new URL('./voltage-history.json', import.meta.url);
const voltageHistoryTemporaryPath = new URL('./voltage-history.json.tmp', import.meta.url);
const voltageHistoryDays = 7;
const dayMs = 24 * 60 * 60 * 1000;
const jstOffsetMs = 9 * 60 * 60 * 1000;

function retainVoltageHistory(history, now) {
  const jstMidnight = Math.floor((now + jstOffsetMs) / dayMs) * dayMs - jstOffsetMs;
  const cutoff = jstMidnight - (voltageHistoryDays - 1) * dayMs;
  return history.filter(sample => sample.timestamp >= cutoff);
}

let voltageHistory = await readFile(voltageHistoryPath, 'utf8')
  .then(body => retainVoltageHistory(JSON.parse(body), Date.now()))
  .catch(error => {
    if (error.code !== 'ENOENT') console.error('Could not load voltage history:', error);
    return [];
  });
let voltageHistoryWrites = Promise.resolve();
let voltageHistoryGeneration = 0;
let voltageTimer;
let voltageSnapshot;
let readingVoltages = false;
const settingsInstance = randomUUID();
let settingsRevision = 0;
let savedGpioSettings = null;

function settingsSnapshot() {
  return 'data: ' + JSON.stringify({
    instance: settingsInstance,
    revision: settingsRevision,
    dac: Object.fromEntries(dacCalibration),
    adc: adcCalibration.rows,
    gpio: savedGpioSettings,
  }) + '\n\n';
}

function broadcastSettings(response) {
  settingsRevision += 1;
  response?.setHeader('X-Settings-Instance', settingsInstance);
  response?.setHeader('X-Settings-Revision', settingsRevision);
  const snapshot = settingsSnapshot();
  for (const stream of settingsStreams) {
    if (!stream.write(snapshot)) stream.destroy();
  }
}

function streamSettings(response) {
  response.writeHead(200, {
    'Content-Type': 'text/event-stream; charset=utf-8',
    'Cache-Control': 'no-store',
    'X-Accel-Buffering': 'no',
  });
  response.write(settingsSnapshot());
  settingsStreams.add(response);
  const heartbeat = setInterval(() => {
    if (!response.write(': keep-alive\n\n')) response.destroy();
  }, 20000);
  response.once('close', () => {
    clearInterval(heartbeat);
    settingsStreams.delete(response);
  });
}

function hardwareRequest(packet, replyLength, host = '127.0.0.1') {
  return new Promise((resolve, reject) => {
    const socket = createConnection({ host, port: 5001 });
    const reply = Buffer.alloc(replyLength);
    let received = 0;
    socket.setTimeout(3000, () => socket.destroy(new Error('Hardware backend timed out')));
    socket.once('connect', () => socket.write(packet));
    socket.on('data', chunk => {
      if (received + chunk.length > replyLength) {
        socket.destroy(new Error('Unexpected hardware backend reply'));
        return;
      }
      received += chunk.copy(reply, received);
    });
    socket.once('error', reject);
    socket.once('close', hadError => {
      if (hadError) return;
      if (received !== replyLength) return reject(new Error('Incomplete hardware backend reply'));
      resolve(reply);
    });
  });
}

async function readDacVoltage(address) {
  const reply = await hardwareRequest(Buffer.from([0x52, address]), 2);
  return reply.readInt16BE() / 100;
}

const pendingVoltageWrites = new Set();
let currentScan;
const lastScans = new Map();

function writeDacSetpoint(address, centivolts, host) {
  const packet = Buffer.from([0x57, address, 0, 0]);
  packet.writeInt16BE(centivolts, 2);
  return hardwareRequest(packet, 0, host);
}


async function setDacVoltage(request, response) {
  if (request.method !== 'POST') {
    response.setHeader('Allow', 'POST');
    return send(response, 405, 'Method not allowed.');
  }
  if (request.headers['content-type']?.split(';', 1)[0].trim().toLowerCase() !== 'application/json') {
    return send(response, 415, 'Expected application/json.');
  }
  let body = '';
  for await (const chunk of request) {
    body += chunk;
    if (Buffer.byteLength(body) > 4096) return send(response, 413, 'Request is too large.');
  }
  let values;
  try {
    values = JSON.parse(body);
  } catch {
    return send(response, 400, 'Invalid JSON.');
  }
  const { address, volts } = values ?? {};
  if (!Number.isInteger(address) || address < 0 || address >= 16 * dacCount || address % 16 > 3) {
    return send(response, 400, 'Invalid DAC channel.');
  }
  if (!Number.isFinite(volts) || Math.abs(volts) > 72) {
    return send(response, 400, 'Enter a voltage from −72 to 72 V.');
  }
  if (hardwareState !== 'ready') return send(response, 503, 'Hardware backend is not ready.');
  if (currentScan?.running) return send(response, 409, 'Stop the scan before changing DAC voltages.');
  if (pendingVoltageWrites.has(address)) return send(response, 409, 'A write is already in progress for this channel.');
  const centivolts = Math.round(Math.abs(volts) * 100 + 1e-9) * Math.sign(volts);
  pendingVoltageWrites.add(address);
  try {
    await writeDacSetpoint(address, centivolts);
    void publishDacReadback(address);
    return send(response, 200, (centivolts / 100).toFixed(2));
  } catch {
    return send(response, 502, 'Could not confirm delivery to the hardware backend.');
  } finally {
    pendingVoltageWrites.delete(address);
  }
}

function sendVoltageEvent(stream, event, value) {
  const header = event ? 'event: ' + event + '\n' : '';
  if (stream.writableLength > 16 * 1024 * 1024) {
    stream.destroy();
    return;
  }
  stream.write(header + 'data: ' + JSON.stringify(value) + '\n\n');
}

function updateVoltageHistory(update) {
  const operation = voltageHistoryWrites.then(async () => {
    const history = update(voltageHistory);
    if (!history) return;
    await writeFile(voltageHistoryTemporaryPath, JSON.stringify(history));
    await rename(voltageHistoryTemporaryPath, voltageHistoryPath);
    voltageHistory = history;
  });
  voltageHistoryWrites = operation.catch(() => {});
  return operation;
}

async function clearVoltageHistory(request, response) {
  if (request.method !== 'DELETE') {
    response.setHeader('Allow', 'DELETE');
    return send(response, 405, 'Method not allowed.');
  }
  voltageHistoryGeneration++;
  try {
    await updateVoltageHistory(() => []);
  } catch (error) {
    console.error('Could not clear voltage history:', error);
    return send(response, 500, 'Could not clear voltage history.');
  }
  for (const stream of voltageStreams) sendVoltageEvent(stream, 'history', []);
  return send(response, 204);
}

async function readDacReadback(address, adcUse) {
  let source = adcUse === 0 ? 'setpoint' : null;
  if (adcUse === 1) {
    try {
      const mapping = (await hardwareRequest(Buffer.from([0x44, 0x41, 0x71, address]), 1)).readInt8();
      if (mapping >= 0 && mapping < 8) source = 'adc';
      if (mapping === -1) source = 'setpoint';
    } catch {
      // The voltage can still be read if the mapping is unavailable.
    }
  }
  const readAt = Date.now();
  try {
    return { address, readAt, volts: await readDacVoltage(address), source };
  } catch {
    return { address, readAt, volts: null, source: null };
  }
}

async function publishDacReadback(address) {
  const reading = await readDacReadback(address, await readAdcUse());
  for (const stream of voltageStreams) sendVoltageEvent(stream, 'readback', [reading]);
}

async function publishVoltages() {
  if (readingVoltages || !voltageStreams.size) return;
  readingVoltages = true;
  const generation = voltageHistoryGeneration;
  try {
    const adcUse = await readAdcUse();
    const readings = await Promise.all(Array.from({ length: dacCount * 4 }, async (_, index) => {
      const address = 16 * Math.floor(index / 4) + index % 4;
      return readDacReadback(address, adcUse);
    }));
    if (!voltageStreams.size) return;
    const sample = { timestamp: Date.now(), readings };
    voltageSnapshot = sample;
    let stored = false;
    let pruned = false;
    try {
      await updateVoltageHistory(history => {
        if (generation !== voltageHistoryGeneration) return null;
        const retained = retainVoltageHistory(history, sample.timestamp);
        pruned = retained.length !== history.length;
        return [...retained, sample];
      });
      stored = generation === voltageHistoryGeneration;
    } catch (error) {
      console.error('Could not save voltage history:', error);
    }
    for (const stream of voltageStreams) {
      if (stored && pruned) sendVoltageEvent(stream, 'history', voltageHistory);
      sendVoltageEvent(stream, '', { ...sample, stored: stored && !pruned });
    }
  } finally {
    readingVoltages = false;
  }
}

function streamVoltages(response) {
  response.writeHead(200, {
    'Content-Type': 'text/event-stream; charset=utf-8',
    'Cache-Control': 'no-store',
    'X-Accel-Buffering': 'no',
  });
  // A history replay may exceed the socket's high-water mark. Let it drain.
  response.write('event: history\ndata: ' + JSON.stringify(voltageHistory) + '\n\n');
  if (voltageSnapshot) response.write('data: ' + JSON.stringify({ ...voltageSnapshot, stored: false }) + '\n\n');
  voltageStreams.add(response);
  if (!voltageTimer) {
    voltageTimer = setInterval(publishVoltages, 30000);
    void publishVoltages();
  }
  response.once('close', () => {
    voltageStreams.delete(response);
    if (voltageStreams.size) return;
    clearInterval(voltageTimer);
    voltageTimer = undefined;
    voltageSnapshot = undefined;
  });
}

async function waitForHardware() {
  const probe = Buffer.from('L');
  console.log('Waiting for the hardware backend at 127.0.0.1:5001');
  while (true) {
    try {
      const reply = await hardwareRequest(probe, 1);
      if (reply[0] === 42) return;
    } catch {
      // The backend may still be starting.
    }
    await delay(1000);
  }
}

async function readGpioSettings() {
  const reply = await hardwareRequest(Buffer.from('DGr'), gpioReadOrder.length);
  return Object.fromEntries(gpioReadOrder.map((pin, index) => [pin, reply.readInt8(index)]));
}

async function digitizeAdc(request, response, channelValue) {
  response.setHeader('Cache-Control', 'no-store');
  const json = (status, value) => send(response, status, JSON.stringify(value), 'application/json; charset=utf-8');
  if (request.method !== 'POST') {
    response.setHeader('Allow', 'POST');
    return json(405, { error: 'Method not allowed.' });
  }
  if (request.headers['content-type']?.split(';', 1)[0].trim().toLowerCase() !== 'application/json') {
    return json(415, { error: 'Expected application/json.' });
  }
  if (!/^[0-7]$/.test(channelValue)) return json(400, { error: 'Enter a test channel from 0 to 7.' });
  if (hardwareState !== 'ready') return json(503, { error: 'Hardware backend is not ready.' });
  if (digitizing) return json(409, { error: 'An ADC capture is already running.' });
  digitizing = true;
  const channel = Number(channelValue);
  try {
    const reply = await hardwareRequest(Buffer.concat([Buffer.from('DAs'), Buffer.from([channel])]), adcSampleCount * 8);
    const elapsedMs = [];
    const volts = [];
    for (let offset = 0; offset < reply.length; offset += 8) {
      const time = reply.readUInt32BE(offset) / 1000;
      const value = reply.readFloatBE(offset + 4);
      if (!Number.isFinite(value) || (offset === 0 ? time !== 0 : time < elapsedMs.at(-1))) {
        throw new Error('Invalid ADC sample');
      }
      elapsedMs.push(time);
      volts.push(value);
    }
    return json(200, { channel, elapsedMs, volts });
  } catch (error) {
    console.error('ADC digitization failed:', error.message);
    return json(502, { error: 'The hardware backend did not return a complete ADC capture.' });
  } finally {
    digitizing = false;
  }
}

async function serveGpioSettings(request, response) {
  response.setHeader('Cache-Control', 'no-store');
  const json = (status, value) => send(response, status, JSON.stringify(value), 'application/json; charset=utf-8');
  if (hardwareState !== 'ready') return json(503, { error: 'Hardware backend is not ready.' });
  if (request.method === 'GET') {
    try {
      return json(200, await readGpioSettings());
    } catch {
      return json(502, { error: 'Could not read GPIO settings from the local hardware backend.' });
    }
  }
  if (request.method !== 'POST') {
    response.setHeader('Allow', 'GET, POST');
    return json(405, { error: 'Method not allowed.' });
  }
  if (request.headers['content-type']?.split(';', 1)[0].trim().toLowerCase() !== 'application/json') {
    return json(415, { error: 'Expected application/json.' });
  }
  let body = '';
  for await (const chunk of request) {
    body += chunk;
    if (Buffer.byteLength(body) > 4096) return json(413, { error: 'Request is too large.' });
  }
  let settings;
  try {
    settings = JSON.parse(body);
  } catch {
    return json(400, { error: 'Invalid JSON.' });
  }
  const pins = gpioWriteOrder.map(pin => settings?.[pin]);
  if (pins.some(pin => !Number.isInteger(pin) || pin < 0 || pin > 31)) {
    return json(400, { error: 'All 13 GPIO assignments must be integer pin numbers from 0 to 31.' });
  }
  if (gpioWritePending) return json(409, { error: 'Another GPIO update is in progress.' });
  gpioWritePending = true;
  try {
    // DGw closes without an acknowledgement. Verify using DGr's different field order.
    await hardwareRequest(Buffer.concat([Buffer.from('DGw'), Buffer.from(pins)]), 0);
    const actual = await readGpioSettings();
    if (gpioWriteOrder.some((pin, index) => actual[pin] !== pins[index])) {
      return json(502, { error: 'GPIO readback differs from the submitted settings.' });
    }
    savedGpioSettings = actual;
    broadcastSettings(response);
    return json(200, actual);
  } catch {
    return json(502, { error: 'Could not confirm the GPIO update. Reload to check the current assignments.' });
  } finally {
    gpioWritePending = false;
  }
}

// The bundled snapshots use plain, double-quoted attributes.
function records(xml, tag) {
  return Array.from(xml.matchAll(new RegExp('<' + tag + '\\b([^>]*)>', 'g')), ([, attrs]) =>
    Object.fromEntries(Array.from(attrs.matchAll(/(\w+)="([^"]*)"/g), ([, key, value]) => [key, value])));
}

const defaultMcsAddress = '202.13.199.49';
const steererPath = process.env.STEERER_XML_PATH || '/home/pi/logfiles/Steerer.xml';
const defaultSteeringPairs = [
  { name: 'H1', field: '0', plus: 19, minus: 18 },
  { name: 'H2', field: '2', plus: 3, minus: 2 },
  { name: 'V1', field: '1', plus: 16, minus: 17 },
  { name: 'V2', field: '3', plus: 0, minus: 1 },
];
const steererAddresses = [0, 1, 2, 3, 16, 17, 18, 19];

function validateSteeringPairs(pairs) {
  if (!Array.isArray(pairs) || pairs.length !== defaultSteeringPairs.length) return null;
  const result = defaultSteeringPairs.map(({ name, field }) => {
    const match = pairs.find(pair => pair?.name === name);
    return { name, field, plus: match?.plus, minus: match?.minus };
  });
  const addresses = result.flatMap(({ plus, minus }) => [plus, minus]);
  return new Set(addresses).size === addresses.length &&
    addresses.every(address => steererAddresses.includes(address) && address < 16 * dacCount)
    ? result : null;
}

function validIpAddress(address) {
  return typeof address === 'string' && /^[0-9a-f:.]+$/i.test(address) && isIP(address) !== 0;
}

function validateRoiRanges(values) {
  if (!Array.isArray(values) || values.length !== 4) return null;
  const bins = values.map(value => typeof value === 'string' && /^\d+$/.test(value) ? Number(value) : value);
  if (!bins.every(bin => Number.isInteger(bin) && bin >= 0 && bin <= 0x7fffffff) ||
      bins[0] >= bins[1] || bins[2] >= bins[3]) return null;
  return bins;
}

async function loadSteererSettings() {
  const defaults = { pairs: defaultSteeringPairs, address: defaultMcsAddress, roi: defaultRoi, scans: defaultScanInputs };
  try {
    const xml = await readFile(steererPath, 'utf8');
    if (!xml.trimEnd().endsWith('</Steerer>')) return defaults;
    const pairs = records(xml, 'pair').map(({ name, plus, minus }) => ({
      name,
      plus: /^\d+$/.test(plus ?? '') ? Number(plus) : NaN,
      minus: /^\d+$/.test(minus ?? '') ? Number(minus) : NaN,
    }));
    const scans = structuredClone(defaultScanInputs);
    for (const { mode, field, value } of records(xml, 'ScanInput')) {
      if (!Object.hasOwn(scans, mode) || !Object.hasOwn(scans[mode], field) || typeof value !== 'string') continue;
      try {
        const decoded = decodeURIComponent(value);
        if (decoded.length <= 128) scans[mode][field] = decoded;
      } catch {
        // Keep the default for an invalid encoded value.
      }
    }
    const address = records(xml, 'MCS')[0]?.address;
    const roiRows = records(xml, 'ROI');
    const savedRoi = ['TAG0', 'TAG1'].flatMap(tag => {
      const row = roiRows.find(entry => entry.tag === tag);
      return [row?.first, row?.last];
    });
    return {
      pairs: validateSteeringPairs(pairs) ?? defaults.pairs,
      address: validIpAddress(address) ? address : defaults.address,
      roi: validateRoiRanges(savedRoi) ?? defaults.roi,
      scans,
    };
  } catch (error) {
    if (error.code !== 'ENOENT') console.error('Could not load Steerer.xml:', error);
    return defaults;
  }
}

let savingSteererSettings = false;

let steererSettingsWrites = Promise.resolve();

function persistSteererSettings(update) {
  const operation = steererSettingsWrites.then(async () => {
    const { pairs, address, ranges, scans } = update();
    const xml = '<?xml version="1.0"?>\n<Steerer>\n  <MCS address="' + address + '"/>\n' +
      pairs.map(({ name, plus, minus }) =>
        '  <pair name="' + name + '" plus="' + plus + '" minus="' + minus + '"/>\n').join('') +
      [0, 1].map(tag => '  <ROI tag="TAG' + tag + '" first="' + ranges[2 * tag] +
        '" last="' + ranges[2 * tag + 1] + '"/>\n').join('') +
      Object.entries(scans).flatMap(([mode, inputs]) => Object.entries(inputs).map(([field, value]) =>
        '  <ScanInput mode="' + mode + '" field="' + field + '" value="' + encodeURIComponent(value) + '"/>\n'
      )).join('') + '</Steerer>\n';
    await mkdir(dirname(steererPath), { recursive: true });
    const temporary = steererPath + '.tmp';
    await writeFile(temporary, xml);
    await rename(temporary, steererPath);
    steeringPairs = pairs;
    roi = ranges;
    scanInputs = scans;
    if (address !== mcsAddress) {
      mcsAddress = address;
      mcsSettingsCache = undefined;
    }
  });
  steererSettingsWrites = operation.catch(() => {});
  return operation;
}

async function saveSteererSettings(request, response, field) {
  if (request.method !== 'POST') {
    response.setHeader('Allow', 'POST');
    return send(response, 405, 'Method not allowed.');
  }
  if (request.headers['content-type']?.split(';', 1)[0].trim().toLowerCase() !== 'application/json') {
    return send(response, 415, 'Expected application/json.');
  }
  let body = '';
  for await (const chunk of request) {
    body += chunk;
    if (Buffer.byteLength(body) > 4096) return send(response, 413, 'Request is too large.');
  }
  let values;
  try {
    values = JSON.parse(body);
  } catch {
    return send(response, 400, 'Invalid JSON.');
  }
  const pairs = field === 'pairs' ? validateSteeringPairs(values) : steeringPairs;
  const address = field === 'address' ? values?.address : mcsAddress;
  const ranges = field === 'roi' ? validateRoiRanges(values) : roi;
  if (!ranges) return send(response, 400, 'Enter valid start and end bins for both TAGs.');
  if (!pairs) return send(response, 400, 'Assign each electrode to exactly one configured DAC channel.');
  if (!validIpAddress(address)) return send(response, 400, 'Enter a valid IPv4 or IPv6 address.');
  if (currentScan?.running) return send(response, 409, 'Stop the scan before changing Steerer settings.');
  if (savingSteererSettings) return send(response, 409, 'Steerer settings are already being saved.');
  savingSteererSettings = true;
  try {
    await persistSteererSettings(() => ({ pairs, address, ranges, scans: scanInputs }));
    const saved = field === 'address' ? { address } : field === 'roi' ? ranges : pairs;
    return send(response, 200, JSON.stringify(saved), 'application/json; charset=utf-8');
  } catch (error) {
    console.error('Could not save Steerer.xml:', error);
    return send(response, 500, 'Could not save Steerer.xml.');
  } finally {
    savingSteererSettings = false;
  }
}

async function readDacSetpoints() {
  try {
    const xml = await readFile('/home/pi/logfiles/DAC.xml', 'utf8');
    if (!xml.trimEnd().endsWith('</root>')) return {};
    const setpoints = {};
    for (const row of records(xml, 'params')) {
      if (!/^\d+$/.test(row.DACnum ?? '') || !/^[0-3]$/.test(row.DACchannel ?? '') || !row.DACval?.trim()) continue;
      const dac = Number(row.DACnum);
      const volts = Number(row.DACval);
      if (dac < dacCount && Number.isFinite(volts)) {
        setpoints[16 * dac + Number(row.DACchannel)] = volts;
      }
    }
    return setpoints;
  } catch {
    return {};
  }
}

async function readAdcUse() {
  if (hardwareState !== 'ready') return null;
  try {
    const reply = await hardwareRequest(Buffer.from('DAr'), 1);
    return reply[0] === 0 || reply[0] === 1 ? reply[0] : null;
  } catch {
    return null;
  }
}

async function loadAdcCalibration(count) {
  const coefficients = new Map();
  await Promise.all(Array.from({ length: 8 }, async (_, channel) => {
    try {
      const reply = await hardwareRequest(Buffer.from([0x44, 0x41, 0x67, channel]), 8);
      const gain = reply.readFloatBE(0);
      const offset = reply.readFloatBE(4);
      if (Number.isFinite(gain) && Number.isFinite(offset)) coefficients.set(channel, { gain, offset });
    } catch {
      // Leave unavailable coefficients blank.
    }
  }));

  const rows = {};
  await Promise.all(Array.from({ length: count * 4 }, async (_, index) => {
    const dac = Math.floor(index / 4);
    const output = index % 4;
    try {
      const reply = await hardwareRequest(Buffer.from([0x44, 0x41, 0x71, 16 * dac + output]), 1);
      const channel = reply.readInt8(0);
      if (channel >= 0 && channel < 8) rows[dac + ':' + output] = { channel, ...coefficients.get(channel) };
    } catch {
      // Leave unavailable mappings blank.
    }
  }));
  return { rows, coefficients };
}

async function loadDacCalibration(count) {
  const calibration = new Map();
  await Promise.all(Array.from({ length: count * 4 }, async (_, index) => {
    const dac = Math.floor(index / 4);
    const channel = index % 4;
    const packet = Buffer.concat([Buffer.from('DCr'), Buffer.from([16 * dac + channel])]);
    try {
      const reply = await hardwareRequest(packet, 4);
      calibration.set(dac + ':' + channel, {
        gain: (reply.readInt16BE(0) / 1000).toFixed(3),
        offset: (reply.readInt16BE(2) / 1000).toFixed(3),
      });
    } catch {
      // Retain the archived coefficients for channels without a live reply.
    }
  }));
  return calibration;
}

async function saveCalibration(request, response, target = 'dac') {
  response.setHeader('Cache-Control', 'no-store');
  const json = (status, value) => send(response, status, JSON.stringify(value), 'application/json; charset=utf-8');
  if (request.method !== 'POST') {
    response.setHeader('Allow', 'POST');
    return json(405, { error: 'Method not allowed.' });
  }
  if (hardwareState !== 'ready') return json(503, { error: 'Hardware backend is not ready.' });
  if (request.headers['content-type']?.split(';', 1)[0].trim().toLowerCase() !== 'application/json') {
    return json(415, { error: 'Expected application/json.' });
  }
  let body = '';
  for await (const chunk of request) {
    body += chunk;
    if (Buffer.byteLength(body) > 4096) return json(413, { error: 'Request is too large.' });
  }
  let values;
  try {
    values = JSON.parse(body);
  } catch {
    return json(400, { error: 'Invalid JSON.' });
  }
  if (target === 'adc') {
    const { adcChannel, gain, offset } = values ?? {};
    if (!Number.isInteger(adcChannel) || adcChannel < 0 || adcChannel > 7) {
      return json(400, { error: 'ADC channel must be a whole number from 0 to 7.' });
    }
    if (![gain, offset].every(Number.isFinite)) {
      return json(400, { error: 'ADC gain and offset must be finite numbers.' });
    }
    const saved = { gain: Math.fround(gain), offset: Math.fround(offset) };
    if (!Object.values(saved).every(Number.isFinite) || (gain !== 0 && saved.gain === 0) ||
        (offset !== 0 && saved.offset === 0)) {
      return json(400, { error: 'ADC gain and offset must fit in a 32-bit float.' });
    }
    if (pendingAdcWrites.has(adcChannel)) return json(409, { error: 'A calibration save is already in progress for this ADC channel.' });
    pendingAdcWrites.add(adcChannel);
    try {
      const packet = Buffer.alloc(12);
      packet.write('DAc');
      packet[3] = adcChannel;
      packet.writeFloatBE(saved.gain, 4);
      packet.writeFloatBE(saved.offset, 8);
      const reply = await hardwareRequest(packet, 1);
      if (reply[0] !== 1) {
        return json(502, { error: 'The hardware backend rejected the ADC calibration save. Check its log for LTC1856.xml write errors.' });
      }
      adcCalibration.coefficients.set(adcChannel, saved);
      for (const row of Object.values(adcCalibration.rows)) {
        if (row.channel === adcChannel) Object.assign(row, saved);
      }
      broadcastSettings(response);
      return json(200, saved);
    } catch (error) {
      console.error('ADC calibration write for channel ' + adcChannel + ': ' + error.message);
      return json(502, { error: 'The hardware backend did not acknowledge the ADC calibration save. Check that it is running a build with DAc support.' });
    } finally {
      pendingAdcWrites.delete(adcChannel);
    }
  }
  const { dac, channel, gain, offset } = values ?? {};
  if (!Number.isInteger(dac) || dac < 0 || dac >= dacCount ||
      !Number.isInteger(channel) || channel < 0 || channel > 3) {
    return json(400, { error: 'Invalid DAC channel.' });
  }
  if (target === 'adc-mapping') {
    const adcChannel = values.adcChannel;
    if (!Number.isInteger(adcChannel) || adcChannel < 0 || adcChannel > 7) {
      return json(400, { error: 'ADC channel must be a whole number from 0 to 7.' });
    }
    const key = dac + ':' + channel;
    if (pendingAdcMappings.has(key)) return json(409, { error: 'An ADC channel save is already in progress for this DAC output.' });
    pendingAdcMappings.add(key);
    try {
      const packet = Buffer.concat([Buffer.from('DAm'), Buffer.from([16 * dac + channel, adcChannel])]);
      const reply = await hardwareRequest(packet, 1);
      if (reply[0] === 1) {
        const row = { channel: adcChannel, ...adcCalibration.coefficients.get(adcChannel) };
        adcCalibration.rows[key] = row;
        broadcastSettings(response);
        return json(200, row);
      }
    } catch {
      // The backend may have disconnected before acknowledging the save.
    } finally {
      pendingAdcMappings.delete(key);
    }
    return json(502, { error: 'Could not confirm the ADC channel mapping was saved to DAC.xml.' });
  }
  if ([gain, offset].some(value => !Number.isFinite(value) || value < -32.768 || value > 32.767)) {
    return json(400, { error: 'Gain and offset must fit the backend range of -32.768 to 32.767.' });
  }
  const coefficients = [gain, offset].map(value => Math.round(value * 1000));

  const key = dac + ':' + channel;
  if (pendingDacWrites.has(key)) return json(409, { error: 'A save is already in progress for this DAC channel.' });
  pendingDacWrites.add(key);
  try {
    const address = 16 * dac + channel;
    const packet = Buffer.from([0x44, 0x43, 0x77, address, 0, 0, 0, 0]);
    packet.writeInt16BE(coefficients[0], 4);
    packet.writeInt16BE(coefficients[1], 6);
    await hardwareRequest(packet, 0);
    const readback = await hardwareRequest(Buffer.from([0x44, 0x43, 0x72, address]), 4);
    const verified = coefficients.every((value, index) => {
      const actual = readback.readInt16BE(index * 2);
      // Existing firmware stores float32 values and truncates when encoding DCr.
      const truncated = Math.trunc(Math.fround(Math.fround(value / 1000) * 1000));
      return actual === value || actual === truncated;
    });
    if (!verified) return json(502, { error: 'DAC calibration readback differs from the submitted pair.' });
    const saved = {
      gain: (coefficients[0] / 1000).toFixed(3),
      offset: (coefficients[1] / 1000).toFixed(3),
    };
    dacCalibration.set(key, saved);
    broadcastSettings(response);
    return json(200, saved);
  } catch {
    return json(502, { error: 'Could not confirm the DAC calibration update.' });
  } finally {
    pendingDacWrites.delete(key);
  }
}

const [boardXml, dacXml, gpioXml, adcXml, roiXml, scanXml] = await Promise.all([
  readSite('server/AD5754.xml'), readSite('server/DAC.xml'), readSite('server/GPIO.xml'),
  readSite('server/LTC1856.xml'),
  readFile(join(snapshots, 'ROI.xml'), 'utf8'), readFile(join(snapshots, 'scan.xml'), 'utf8'),
]);
const dacCount = Number(records(boardXml, 'Number_of_DACs')[0].Number);
if (!Number.isInteger(dacCount) || dacCount < 1 || dacCount > 16) {
  throw new Error('Invalid DAC count in the archived AD5754 configuration');
}
const defaultRoi = validateRoiRanges(records(roiXml, 'params').flatMap(row => [row.FirstChannel, row.LastChannel]));
const scan = records(scanXml, 'params')[0];
const defaultScanInputs = {
  '1d': {
    theElectrode: scan.theElectrode || 'H1',
    ScanFirst: scan.Start ?? '',
    ScanLast: scan.Stop ?? '',
    ScanStep: scan.StepV ?? '',
    StepDuration: scan.tStep ?? '',
    ScanIterations: scan.Iterations ?? '',
    AddressSteerer: '',
  },
};
const { ScanIterations: defaultIterations, ...sharedScanInputs } = defaultScanInputs['1d'];
defaultScanInputs['2d'] = {
  ...sharedScanInputs,
  theElectrode2: 'H2',
  ScanFirst2: scan.Start ?? '',
  ScanLast2: scan.Stop ?? '',
};
let { pairs: steeringPairs, address: mcsAddress, roi, scans: scanInputs } = await loadSteererSettings();
let hardwareState = 'offline';
let dacCalibration = new Map();
let adcCalibration = { rows: {}, coefficients: new Map() };
const dacChannels = records(dacXml, 'params');
const gpioPins = {
  GPIO: Object.fromEntries(records(gpioXml, 'params').map(row => [row.ch_panel, row.ch_GPIO])),
  DAC: records(boardXml, 'GPIO_Params')[0],
  ADC: records(adcXml, 'GPIO_Params')[0],
};

async function saveScanInput(request, response) {
  if (request.method !== 'POST') {
    response.setHeader('Allow', 'POST');
    return send(response, 405, 'Method not allowed.');
  }
  if (request.headers['content-type']?.split(';', 1)[0].trim().toLowerCase() !== 'application/json') {
    return send(response, 415, 'Expected application/json.');
  }
  let body = '';
  for await (const chunk of request) {
    body += chunk;
    if (Buffer.byteLength(body) > 4096) return send(response, 413, 'Request is too large.');
  }
  let update;
  try {
    update = JSON.parse(body);
  } catch {
    return send(response, 400, 'Invalid JSON.');
  }
  const { mode, field, value } = update ?? {};
  if (!Object.hasOwn(scanInputs, mode) || typeof field !== 'string' || !Object.hasOwn(scanInputs[mode], field) ||
      typeof value !== 'string' || value.length > 128) {
    return send(response, 400, 'Invalid scan input.');
  }
  try {
    await persistSteererSettings(() => ({
      pairs: steeringPairs, address: mcsAddress, ranges: roi,
      scans: { ...scanInputs, [mode]: { ...scanInputs[mode], [field]: value } },
    }));
    return send(response, 204);
  } catch (error) {
    console.error('Could not save scan inputs:', error);
    return send(response, 500, 'Could not save the scan input.');
  }
}


for (const name of panels) {
  const template = await readSite(name);
  const html = template.replaceAll('{{DAC_COUNT}}', String(dacCount))
    .replace('imgSpectrum.src = getSpectrum();', 'imgSpectrum.hidden = true;')
    .replaceAll('parseFloat(this.responseText).toFixed(1)', '(this.responseText === "" ? "—" : parseFloat(this.responseText).toFixed(1))')
    .replaceAll('thisValue.toFixed(2)', 'Number.isFinite(thisValue) ? thisValue.toFixed(2) : "—"');
  pages.set('/' + name, html);
}

function dacValue(params, key, digits, fallback = '') {
  const row = dacChannels.find(row => row.DACchannel === params.get('ch') && row.DACnum === params.get('num'));
  return row?.[key] === undefined ? fallback : Number(row[key]).toFixed(digits);
}

function readMcsPayload(host, command, minBytes, maxBytes) {
  return new Promise((resolve, reject) => {
    const packet = Buffer.alloc(4097);
    packet.write(command);
    const socket = createConnection({ host, port: 6342 });
    const timeout = setTimeout(() => socket.destroy(new Error('MCS read timed out')), 3000);
    const reply = Buffer.alloc(4 + maxBytes);
    let received = 0;
    socket.once('connect', () => socket.write(packet));
    socket.on('data', chunk => {
      if (received + chunk.length > reply.length) {
        socket.destroy(new Error('Unexpected MCS reply size'));
        return;
      }
      received += chunk.copy(reply, received);
      if (received < 4) return;
      const size = reply.readUInt32BE();
      if (size < minBytes || size > maxBytes || received > 4 + size) {
        socket.destroy(new Error('Unexpected MCS payload size'));
      } else if (received === 4 + size) {
        resolve(reply.subarray(4, received));
        socket.destroy();
      }
    });
    socket.once('error', reject);
    socket.once('close', () => {
      clearTimeout(timeout);
      reject(new Error('Incomplete MCS reply'));
    });
  });
}

async function readMcsRoi(host, tag, first, last) {
  const reply = await readMcsPayload(host, ':8:' + tag + ':' + first + ':' + last, 8, 8);
  return { acquisitionMs: reply.readUInt32BE(0), counts: reply.readUInt32BE(4) };
}

let mcsSettingsCache;

function readMcsSettings(host) {
  if (mcsSettingsCache?.host === host && Date.now() < mcsSettingsCache.expires) {
    return mcsSettingsCache.request;
  }
  const cache = { host, expires: Infinity };
  cache.request = readMcsPayload(host, ':T:0:', 4, 16 * 1024).then(reply => {
    const limit = reply.readInt32LE(0);
    if (limit < 1) throw new Error('Invalid MCS spectrum length');
    cache.expires = Date.now() + 10000;
    return { limit, payload: reply };
  }).catch(error => {
    if (mcsSettingsCache === cache) mcsSettingsCache = undefined;
    throw error;
  });
  mcsSettingsCache = cache;
  return cache.request;
}

async function serveMcsRates(response, params) {
  response.setHeader('Cache-Control', 'no-store');
  const host = mcsAddress;
  response.setHeader('X-MCS-Address', host);
  const ranges = [0, 1].map(tag => ['first', 'last'].map(key => {
    const value = params.get(key + tag);
    return /^\d+$/.test(value ?? '') ? Number(value) : NaN;
  }));
  try {
    const { limit } = await readMcsSettings(host);
    const exceeding = ranges.flatMap(([first, last], tag) => first > limit || last > limit ? ['TAG' + tag] : []);
    if (exceeding.length) {
      return send(response, 422, exceeding.join(' and ') + ' ROI exceeds the MCS limit of ' + limit + ' bins.');
    }
    if (ranges.some(([first, last]) => !Number.isInteger(first) || !Number.isInteger(last) || first >= last)) {
      return send(response, 400, 'Enter valid bin ranges for TAG0 and TAG1.');
    }
    const samples = await Promise.all(ranges.map(([first, last], tag) => readMcsRoi(host, tag, first, last)));
    return send(response, 200, JSON.stringify(samples), 'application/json; charset=utf-8');
  } catch {
    return send(response, 503, 'MCS rate read unavailable. Retrying…');
  }
}

async function serveMcsSpectrum(response, params) {
  const host = mcsAddress;
  response.setHeader('Cache-Control', 'no-store');
  const [tag, first, last] = ['tag', 'first', 'last'].map(key => {
    const value = params.get(key);
    return /^\d+$/.test(value ?? '') ? Number(value) : NaN;
  });
  if (![0, 1].includes(tag) || !Number.isSafeInteger(first) || !Number.isSafeInteger(last) || first >= last) {
    return send(response, 400, 'Enter a valid ROI bin range.');
  }
  try {
    const { limit, payload } = await readMcsSettings(host);
    const width = last - first;
    if (last > limit) return send(response, 422, 'ROI exceeds the MCS limit of ' + limit + ' bins.');
    if (width > 1000000) return send(response, 422, 'Select at most 1,000,000 bins to display.');
    // Legacy settings layout: ACQSETTING.bitshift at 40, BOARDSETTING.fstchan at 80 + 96.
    const shift = payload.readUInt32LE(40) & 0xff;
    const binWidth = 0.1 * 2 ** shift;
    const firstTof = (2 * payload.readDoubleLE(176) + first) * binWidth;
    if (!Number.isFinite(firstTof)) throw new Error('Invalid MCS time-of-flight settings');

    const bytes = 4 * width;
    const reply = await readMcsPayload(host, ':D:0:' + tag + ':' + first + ':' + width, bytes, bytes + 4);
    if (reply.length !== bytes && reply.length !== bytes + 4) throw new Error('Unexpected spectrum length');
    // The legacy reader skips one word. Only skip it when the reply contains an extra word.
    const offset = reply.length - bytes;
    const counts = Array.from({ length: width }, (_, index) => reply.readUInt32LE(offset + 4 * index));
    return send(response, 200, JSON.stringify({ binWidth, firstTof, counts, limit }), 'application/json; charset=utf-8');
  } catch {
    return send(response, 503, 'MCS spectrum unavailable. Click the ROI label to retry.');
  }
}

function scanSnapshot(job = currentScan) {
  if (!job) return null;
  const { id, mode, electrode, steererAddress, running, message, applied } = job;
  const state = { id, mode, electrode, steererAddress, running, message, applied, bounds: job.bounds };
  if (mode === '2d') return {
    ...state,
    electrode2: job.electrode2,
    x: job.x.map(volts => volts / 100),
    y: job.y.map(volts => volts / 100),
    rates: job.rates,
    activePoint: job.activePoint,
    completed: job.completed === true,
  };
  return { ...state, activeVoltage: job.activeVoltage, points: job.points.map(point => ({
    volts: point.voltage / 100,
    rates: point.totals.map(({ counts, elapsed }) => elapsed > 0 ? 1000 * counts / elapsed : null),
  })) };
}

function prepareScan(values) {
  const {
    mode = '1d', electrode, electrode2, steererAddress: inputAddress = '', start, end, start2, end2,
    step, seconds, iterations: requestedIterations, ranges,
  } = values ?? {};
  if (mode !== '1d' && mode !== '2d') throw new Error('Choose a valid scan mode.');
  const is2D = mode === '2d';
  const iterations = is2D ? 1 : requestedIterations;
  const steererAddress = typeof inputAddress === 'string' ? inputAddress.trim() || '127.0.0.1' : inputAddress;
  if (!validIpAddress(steererAddress)) throw new Error('Enter a valid Steerer IPv4 or IPv6 address.');

  const axes = (is2D ? [electrode, electrode2] : [electrode]).map(name => {
    const names = name === 'H Shift' ? ['H1', 'H2'] : name === 'V Shift' ? ['V1', 'V2'] : [name];
    return names.map(deflector => steeringPairs.find(pair => pair.name === deflector));
  });
  const pairs = axes.flat();
  if (pairs.some(pair => !pair || [pair.plus, pair.minus].some(address => address >= 16 * dacCount))) {
    throw new Error('Choose scan electrodes with configured DAC channels.');
  }
  if (new Set(pairs.flatMap(pair => [pair.plus, pair.minus])).size !== pairs.length * 2) {
    throw new Error('Choose two scan axes that use different DAC channels.');
  }
  const limits = is2D ? [start, end, start2, end2] : [start, end];
  if (limits.some(voltage => !Number.isFinite(voltage) || Math.abs(voltage) > 144) ||
      !Number.isFinite(step) || step < 0.01 || step > 288 ||
      !Number.isFinite(seconds) || seconds <= 0 || seconds > 3600 ||
      !Number.isInteger(iterations) || iterations < 1 || iterations > 1000) {
    throw new Error('Enter voltages within ±144 V, a step from 0.01 to 288 V, a positive dwell up to 3600 s, and 1–1000 iterations.');
  }
  if (!Array.isArray(ranges) || ranges.length !== 2 || ranges.some(range =>
    !Array.isArray(range) || range.length !== 2 ||
    range.some(bin => !Number.isSafeInteger(bin) || bin < 0) || range[0] >= range[1])) {
    throw new Error('Enter valid bin ranges for TAG0 and TAG1.');
  }

  const toCentivolts = volts => Math.round(Math.abs(volts) * 100 + 1e-9) * Math.sign(volts);
  const stride = toCentivolts(step);
  function grid(from, to) {
    const first = toCentivolts(from);
    const last = toCentivolts(to);
    const count = Math.floor(Math.abs(last - first) / stride) + 1;
    return Array.from({ length: count }, (_, index) => first + (last < first ? -1 : 1) * stride * index);
  }
  const x = grid(start, end);
  const y = is2D ? grid(start2, end2) : [];
  const pointLimit = is2D ? 32768 : 10000;
  if (x.length * (is2D ? y.length : iterations) > pointLimit) {
    throw new Error('Choose at most ' + pointLimit.toLocaleString('en-US') + ' measurement points across the scan.');
  }
  const job = { id: randomUUID(), mode, electrode, steererAddress, axes, seconds, iterations, ranges, bounds: limits,
    running: true, message: 'Checking MCS…', controller: new AbortController(), applied: {} };
  if (is2D) {
    return { ...job, electrode2, x, y, rates: y.map(() => x.map(() => null)), activePoint: null };
  }
  return { ...job, activeVoltage: null, points: x.map(voltage => ({
    voltage, totals: [{ counts: 0, elapsed: 0 }, { counts: 0, elapsed: 0 }],
  })) };
}

async function runAdaptiveScan(job, measure) {
  let xIndex = 0;
  const lastX = job.x.length - 1;
  for (const [yIndex, y] of job.y.entries()) {
    const direction = yIndex % 2 === 0 ? 1 : -1;
    let signalSteps = 0;
    let noIonSteps = 0;
    let foundRegion = false;
    while (true) {
      const x = job.x[xIndex];
      job.message = 'Row ' + (yIndex + 1) + '/' + job.y.length + ' · ' +
        (x / 100).toFixed(2) + ', ' + (y / 100).toFixed(2) + ' V';
      const changes = await measure([x, y]);
      const counts = changes[0].counts + changes[1].counts;
      const elapsed = changes[0].elapsed + changes[1].elapsed;
      const measuredRate = 1000 * counts / elapsed;
      job.rates[yIndex][xIndex] = measuredRate;
      const rate = Number(measuredRate.toFixed(2));

      if (foundRegion) {
        noIonSteps = rate < 0.1 ? noIonSteps + 1 : 0;
      } else {
        signalSteps = rate > 1 ? signalSteps + 1 : 0;
        foundRegion = signalSteps >= 4;
      }
      const nextX = xIndex + direction;
      if (noIonSteps >= 4) {
        xIndex = Math.max(0, Math.min(lastX, xIndex - direction));
        break;
      }
      if (nextX < 0 || nextX > lastX) break;
      xIndex = nextX;
    }
  }
}

async function writeScanVoltages(axes, voltages, host, applied) {
  for (const [axis, voltage] of voltages.entries()) {
    for (const [index, pair] of axes[axis].entries()) {
      const difference = index === 0 ? voltage : -voltage;
      const plus = Math.trunc(difference / 2);
      for (const [address, centivolts] of [[pair.plus, plus], [pair.minus, plus - difference]]) {
        await writeDacSetpoint(address, centivolts, host);
        applied[address] = centivolts / 100;
        if (host === '127.0.0.1') void publishDacReadback(address);
      }
    }
  }
}

async function runScan(job) {
  const host = mcsAddress;
  const { signal } = job.controller;
  const sample = () => Promise.all(job.ranges.map(([first, last], tag) => readMcsRoi(host, tag, first, last)));
  const is2D = job.mode === '2d';
  let settleMs = 2000;

  async function measure(voltages) {
    signal.throwIfAborted();
    await writeScanVoltages(job.axes, voltages, job.steererAddress, job.applied);
    if (is2D) job.activePoint = voltages.map(voltage => voltage / 100);
    else job.activeVoltage = voltages[0] / 100;
    await delay(settleMs, undefined, { signal });
    settleMs = is2D ? 250 : 1000;
    const baseline = await sample();
    await delay(job.seconds * 1000, undefined, { signal });
    const final = await sample();
    signal.throwIfAborted();
    const changes = final.map((reading, tag) => ({
      counts: reading.counts - baseline[tag].counts,
      elapsed: reading.acquisitionMs - baseline[tag].acquisitionMs,
    }));
    if (changes.some(({ counts, elapsed }) => counts < 0 || elapsed <= 0)) {
      throw new Error('MCS acquisition stopped or reset during measurement.');
    }
    return changes;
  }

  try {
    const { limit } = await readMcsSettings(host);
    if (job.ranges.some(([, last]) => last > limit)) throw new Error('An ROI exceeds the MCS limit of ' + limit + ' bins.');
    signal.throwIfAborted();
    await sample();
    signal.throwIfAborted();
    if (is2D) {
      await runAdaptiveScan(job, measure);
    } else {
      for (let iteration = 1; iteration <= job.iterations; iteration++) {
        const points = iteration % 2 === 1 ? job.points : [...job.points].reverse();
        for (const point of points) {
          job.message = 'Iteration ' + iteration + '/' + job.iterations + ' · ' + (point.voltage / 100).toFixed(2) + ' V';
          const changes = await measure([point.voltage]);
          changes.forEach(({ counts, elapsed }, tag) => {
            point.totals[tag].counts += counts;
            point.totals[tag].elapsed += elapsed;
          });
        }
      }
    }
    job.completed = true;
    job.message = 'Scan complete.';
  } catch (error) {
    job.message = signal.aborted ? 'Scan stopped.' : 'Scan ended: ' + error.message;
  } finally {
    job.running = false;
  }
}

async function applyScanCenter(request, response) {
  if (request.method !== 'POST') {
    response.setHeader('Allow', 'POST');
    return send(response, 405, 'Method not allowed.');
  }
  if (request.headers['content-type']?.split(';', 1)[0].trim().toLowerCase() !== 'application/json') {
    return send(response, 415, 'Expected application/json.');
  }
  let body = '';
  for await (const chunk of request) {
    body += chunk;
    if (Buffer.byteLength(body) > 4096) return send(response, 413, 'Request is too large.');
  }
  let values;
  try {
    values = JSON.parse(body);
  } catch {
    return send(response, 400, 'Invalid JSON.');
  }
  const job = lastScans.get('2d');
  if (!job?.completed || job.id !== values?.id) return send(response, 409, 'The completed scan is no longer available.');
  if (currentScan?.running || pendingVoltageWrites.size || savingSteererSettings) {
    return send(response, 409, 'Wait for the current scan or settings change to finish.');
  }
  if (job.axes.flat().some(pair => !steeringPairs.some(current =>
    current.name === pair.name && current.plus === pair.plus && current.minus === pair.minus))) {
    return send(response, 409, 'Electrode assignments changed after the scan.');
  }
  const voltages = [values.x, values.y].map(value => Number.isFinite(value) ? Math.round(value * 100) : NaN);
  if (![job.x, job.y].every((axis, index) => Number.isFinite(voltages[index]) &&
    voltages[index] >= Math.min(axis[0], axis.at(-1)) && voltages[index] <= Math.max(axis[0], axis.at(-1)))) {
    return send(response, 400, 'The center is outside the scan grid.');
  }
  const applied = {};
  const addresses = job.axes.flatMap(axis => axis.flatMap(pair => [pair.plus, pair.minus]));
  for (const address of addresses) pendingVoltageWrites.add(address);
  let status = 200;
  try {
    await writeScanVoltages(job.axes, voltages, job.steererAddress, applied);
  } catch {
    status = 502;
  } finally {
    for (const address of addresses) pendingVoltageWrites.delete(address);
  }
  return send(response, status, JSON.stringify({
    applied, host: job.steererAddress,
    ...(status === 502 && { error: 'Could not confirm all center setpoints. Updated fields show the writes that completed.' }),
  }), 'application/json; charset=utf-8');
}

function downloadScanResult(request, response, params) {
  if (request.method !== 'GET') {
    response.setHeader('Allow', 'GET');
    return send(response, 405, 'Method not allowed.');
  }
  const job = lastScans.get(params.get('mode'));
  if (!job || job.id !== params.get('id')) return send(response, 409, 'The displayed scan is no longer available.');
  const scan = scanSnapshot(job);
  const is2D = scan.mode === '2d';
  const format = params.get('format');
  if (format !== 'csv' && !(is2D && format === 'raw')) return send(response, 400, 'Invalid scan file format.');
  const hasData = is2D ? scan.rates.some(row => row.some(rate => rate !== null))
    : scan.points.some(point => point.rates.some(rate => rate !== null));
  if (!hasData) return send(response, 409, 'There are no measured scan points to save yet.');

  const stem = params.get('name') ?? 'scan-' + scan.mode + '-' + scan.id.slice(0, 8);
  if (!stem.trim() || stem.length > 180 || /[<>:"/\\|?*\x00-\x1f]/.test(stem) || /[. ]$/.test(stem)) {
    return send(response, 400, 'Enter a valid filename without an extension.');
  }
  const name = stem + '.' + format.toUpperCase();
  response.setHeader('Cache-Control', 'no-store');
  const encodedName = encodeURIComponent(name).replace(/['()*]/g, char =>
    '%' + char.charCodeAt(0).toString(16).toUpperCase());
  response.setHeader('Content-Disposition', "attachment; filename*=UTF-8''" + encodedName);
  if (format === 'raw') {
    const raw = scan.rates.map(row => row.join('\t')).join('\r\n') + '\r\n';
    return send(response, 200, raw, 'application/octet-stream');
  }
  const rows = is2D
    ? scan.y.flatMap((y, row) => scan.x.map((x, column) => [x, y, scan.rates[row][column]]))
    : scan.points.filter(point => point.rates.some(rate => rate !== null))
      .map(point => [point.volts, ...point.rates]);
  const header = is2D
    ? [scan.electrode + '_voltage_V', scan.electrode2 + '_voltage_V', 'rate_cps']
    : [scan.electrode + '_voltage_V', 'TAG0_rate_cps', 'TAG1_rate_cps'];
  const csv = [header, ...rows].map(row => row.join(',')).join('\r\n') + '\r\n';
  return send(response, 200, csv, 'text/csv; charset=utf-8');
}

async function serveSteererScan(request, response, mode) {
  response.setHeader('Cache-Control', 'no-store');
  const json = (status, value) => send(response, status, JSON.stringify(value), 'application/json; charset=utf-8');
  if (request.method === 'GET') {
    const job = currentScan?.running || !mode ? currentScan : lastScans.get(mode);
    return json(200, job ? scanSnapshot(job) : null);
  }
  if (request.method === 'DELETE') {
    if (currentScan?.running) {
      currentScan.message = 'Stopping scan…';
      currentScan.controller.abort();
    }
    return json(200, scanSnapshot());
  }
  if (request.method !== 'POST') {
    response.setHeader('Allow', 'GET, POST, DELETE');
    return send(response, 405, 'Method not allowed.');
  }
  if (request.headers['content-type']?.split(';', 1)[0].trim().toLowerCase() !== 'application/json') {
    return send(response, 415, 'Expected application/json.');
  }
  let body = '';
  for await (const chunk of request) {
    body += chunk;
    if (Buffer.byteLength(body) > 4096) return send(response, 413, 'Request is too large.');
  }
  if (currentScan?.running || pendingVoltageWrites.size || savingSteererSettings) {
    return send(response, 409, 'A scan, DAC write, or assignment save is in progress.');
  }
  try {
    currentScan = prepareScan(JSON.parse(body));
  } catch (error) {
    return send(response, 400, error.message);
  }
  lastScans.set(currentScan.mode, currentScan);
  void runScan(currentScan);
  return json(202, scanSnapshot());
}

const previewReads = new Map(Object.entries({
  'getDAC.php': params => dacValue(params, 'DACval', 2),
  'readDAC.php': async params => {
    const dac = params.get('num') ?? '';
    const channel = params.get('ch') ?? '';
    if (!/^(?:0|[1-9]\d*)$/.test(dac) || Number(dac) >= dacCount || !/^[0-3]$/.test(channel)) return '';

    const address = 16 * Number(dac) + Number(channel);
    try {
      return (await readDacVoltage(address)).toFixed(2);
    } catch {
      return '';
    }
  },
  'readGPIO.php': () => '0',
  'getDAC_Calib.php': params => {
    const live = dacCalibration.get(params.get('num') + ':' + params.get('ch'));
    return params.get('param') === 'gain'
      ? live?.gain ?? dacValue(params, 'DACgain', 3)
      : live?.offset ?? dacValue(params, 'DACoffset', 3);
  },
  'getGPIO.php': params => {
    const device = params.get('Device');
    return Object.hasOwn(gpioPins, device) && Object.hasOwn(gpioPins[device], params.get('ch'))
      ? gpioPins[device][params.get('ch')] : '';
  },
  'getROI.php': () => roi.join(','),
  'getScanXML.php': params => {
    const entry = params.get('Entry');
    return entry === 'MCS' ? mcsAddress
      : Object.hasOwn(scan, entry) ? scan[entry] : '';
  },
}));
const contentTypes = {
  '.html': 'text/html; charset=utf-8', '.css': 'text/css; charset=utf-8', '.js': 'text/javascript; charset=utf-8',
  '.png': 'image/png', '.pdf': 'application/pdf', '.zip': 'application/zip',
  '.xml': 'application/xml', '.ico': 'image/x-icon',
};
const staticAsset = /^(?:\/(?:server|hardware)\.html|\/kiss-mrtof-webserver-user-guide(?:-ja)?\.pdf|\/guide\/(?:guide\.css|(?:header|steerer-dac|pinout|history|rates|spectra|scan|scan2controls|heatmap|plot-buttons|calibration|gpio|adc-capture|backend-offline-banner)\.png)|\/(?:RPi|wnsc_logo)\.png|\/cpu-temperature\.js|\/favicon\.ico|\/MacClient\.zip|\/charts\/plotly\/4\.3\.0\/plotly-(?:basic|cartesian)\.min\.js|\/webserver\/Pinout\.png|\/hardware_file\/AD5754_(?:en|jp)\.pdf|\/server\/(?:[A-Za-z0-9_]+(?:\.(?:c|h|cpp|hpp)\.html|\.xml)|Makefile\.html))$/;

const runtimeConfigPath = /^\/server\/config\/(AD5754|DAC|GPIO|LTC1856|Steerer)\.xml$/;
const runtimeConfigDirectories = [
  '/home/pi/logfiles',
  fileURLToPath(new URL('../../logfiles/', import.meta.url)),
];

async function readRuntimeConfig(name) {
  for (const directory of runtimeConfigDirectories) {
    try {
      return await readFile(join(directory, name));
    } catch (error) {
      if (!['ENOENT', 'ENOTDIR', 'EACCES', 'EPERM'].includes(error.code)) throw error;
    }
  }
  return readFile(join(site, 'server', 'config', name));
}

function send(response, status, body, type = 'text/plain; charset=utf-8') {
  response.writeHead(status, { 'Content-Type': type, 'X-Content-Type-Options': 'nosniff' });
  response.end(body);
}

const server = createServer(async (request, response) => {
  try {
    const url = new URL(request.url, 'http://localhost');
    const path = url.pathname === '/' ? '/index.html' : url.pathname;
    if (path === '/index.html' || path === '/commands.html') {
      const language = url.searchParams.get('lang');
      response.setHeader('Cache-Control', 'private, no-cache');
      response.setHeader('Vary', 'Cookie');
      if (language === 'en' || language === 'ja') {
        response.writeHead(303, {
          'Set-Cookie': `steerer-guide-lang=${language}; Path=/; Max-Age=31536000; SameSite=Lax; HttpOnly`,
          Location: url.pathname,
        });
        return response.end();
      }
      const japanese = request.headers.cookie?.split(';').some(cookie => cookie.trim() === 'steerer-guide-lang=ja');
      const file = japanese ? path.slice(1, -5) + '-ja.html' : path.slice(1);
      return send(response, 200, await readSite(file), contentTypes['.html']);
    }
    if (path === '/webserver/scan-input') return await saveScanInput(request, response);
    if (path === '/webserver/steerer-scan/center') return await applyScanCenter(request, response);
    if (path === '/webserver/steerer-scan/export') return downloadScanResult(request, response, url.searchParams);
    if (path === '/webserver/steerer-scan') return await serveSteererScan(request, response, url.searchParams.get('mode'));
    if (path === '/webserver/mcs-spectrum' && request.method === 'GET') return await serveMcsSpectrum(response, url.searchParams);
    if (path === '/webserver/mcs-rates' && request.method === 'GET') return await serveMcsRates(response, url.searchParams);
    if (path === '/webserver/steerer-assignment') return await saveSteererSettings(request, response, 'pairs');
    if (path === '/webserver/roi-settings') return await saveSteererSettings(request, response, 'roi');
    if (path === '/webserver/mcs-address') return await saveSteererSettings(request, response, 'address');
    if (path === '/webserver/dac-voltage') return await setDacVoltage(request, response);
    if (path === '/webserver/voltage-history') return await clearVoltageHistory(request, response);
    if (path === '/webserver/voltage-events' && request.method === 'GET') return streamVoltages(response);
    if (path === '/webserver/settings-events' && request.method === 'GET') return streamSettings(response);
    if (path === gpioSettingsPath) return await serveGpioSettings(request, response);
    if (path === '/webserver/adc-digitize') return await digitizeAdc(request, response, url.searchParams.get('channel'));
    if (path === '/webserver/dac-calibration') return await saveCalibration(request, response);
    if (path === '/webserver/adc-channel') return await saveCalibration(request, response, 'adc-mapping');
    if (path === '/webserver/adc-calibration') return await saveCalibration(request, response, 'adc');
    if (request.method === 'POST' && path.startsWith(panelDirectory)) {
      const read = previewReads.get(path.slice(panelDirectory.length));
      if (!read) return send(response, 501, 'This operation requires the hardware backend.');
      let body = '';
      for await (const chunk of request) {
        body += chunk;
        if (body.length > 4096) return send(response, 413, 'Form is too large.');
      }
      return send(response, 200, await read(new URLSearchParams(body)));
    }
    if (request.method !== 'GET' && request.method !== 'HEAD') {
      response.setHeader('Allow', 'GET, HEAD');
      return send(response, 405, 'Method not allowed.');
    }
    if (path === '/webserver/hardware-status') {
      response.setHeader('Cache-Control', 'no-store');
      return send(response, 200, JSON.stringify(hardwareState), 'application/json; charset=utf-8');
    }
    if (path === '/webserver/cpu-temperature') {
      response.setHeader('Cache-Control', 'no-store');
      let temperatureC = null;
      try {
        const value = (await readFile('/sys/class/thermal/thermal_zone0/temp', 'utf8')).trim();
        if (/^-?\d+$/.test(value) && Number.isSafeInteger(Number(value))) temperatureC = Number(value) / 1000;
      } catch {
        // The thermal sensor may be unavailable on this host.
      }
      return send(response, temperatureC === null ? 503 : 200,
        JSON.stringify({ temperatureC }), 'application/json; charset=utf-8');
    }
    if (path === '/webdiagnostic.html') {
      const use = await readAdcUse();
      response.setHeader('Cache-Control', 'no-store');
      const html = pages.get(path)
        .replace('{{ADC_USE}}', JSON.stringify(use))
        .replace('{{ADC_CALIBRATION}}', JSON.stringify(adcCalibration.rows))
        .replace('{{BACKEND_BANNER_VISIBILITY}}', hardwareState === 'offline' ? '' : 'hidden')
        .replace('{{HARDWARE_STATE}}', JSON.stringify(hardwareState));
      return send(response, 200, html, contentTypes['.html']);
    }
    if (path === '/webserver/webserver.html') {
      response.setHeader('Cache-Control', 'no-store');
      const setpoints = await readDacSetpoints();
      const html = pages.get(path)
        .replace('{{DAC_SETPOINTS}}', JSON.stringify(setpoints))
        .replace('{{STEERING_PAIRS}}', JSON.stringify(steeringPairs))
        .replace('{{DEFAULT_STEERING_PAIRS}}', JSON.stringify(defaultSteeringPairs))
        .replace('{{SCAN_INPUTS}}', () => JSON.stringify({ ...scanInputs, AddressMCS: mcsAddress }).replaceAll('<', '\\u003c'));
      return send(response, 200, html, contentTypes['.html']);
    }
    if (pages.has(path)) return send(response, 200, pages.get(path), contentTypes['.html']);
    if (path === '/webserver/imgMenu.php' || path === '/webserver/batsu.php') {
      const label = path.endsWith('/batsu.php')
        ? (url.searchParams.get('on') === '0' ? 'x' : 'o')
        : url.searchParams.get('name') ?? '';
      const requestedColor = url.searchParams.get('color');
      const color = ['green', 'grey', 'red'].includes(requestedColor) ? requestedColor : 'white';
      const file = encodeURIComponent(label) + '.' + color + '.png';
      return send(response, 200, await readFile(join(graphics, file)), 'image/png');
    }
    const config = runtimeConfigPath.exec(path);
    if (config) {
      const xml = await readRuntimeConfig(config[1] + '.xml');
      response.setHeader('Cache-Control', 'no-store');
      return send(response, 200, xml, contentTypes['.xml']);
    }
    if (staticAsset.test(path)) {
      return send(response, 200, await readFile(join(site, path)), contentTypes[extname(path)]);
    }
    return send(response, 404, 'File not found.');
  } catch (error) {
    if (error.code === 'ENOENT' || error.code === 'ENAMETOOLONG') {
      return send(response, 404, 'File not found.');
    }
    console.error(error);
    return send(response, 500, 'Internal server error.');
  }
});

const host = process.env.HOST || '0.0.0.0';
const port = Number(process.env.PORT ?? 80);
server.on('error', error => {
  if (error.code === 'EADDRINUSE') {
    console.error(`Cannot start the Node.js website. ${host}:${port} is already in use.`);
    const alternatePort = port === 8080 ? 8081 : 8080;
    execFile('ss', ['-H', '-ltnp', 'sport', '=', ':' + port], { timeout: 2000 }, (lookupError, output) => {
      const listeners = new Set();
      if (!lookupError) {
        for (const [, name, pid] of output.matchAll(/\("([^"]+)",pid=(\d+),fd=\d+\)/g)) {
          listeners.add(`${name} (PID ${pid})`);
        }
      }
      if (listeners.size) {
        console.error(`Processes listening on port ${port}: ${[...listeners].join(', ')}`);
      } else {
        console.error(`Listener details unavailable. On the Pi, try sudo ss -ltnp 'sport = :${port}'.`);
      }
      console.error(`To use a different port, run PORT=${alternatePort} npm start.`);
    });
  } else {
    console.error('Node.js website server error:', error);
  }
  process.exitCode = 1;
});
server.listen(port, host, async () => {
  console.log('Node.js preview listening on http://' + host + ':' + server.address().port);
  await waitForHardware();
  console.log('Received proof-of-life reply from the hardware backend at 127.0.0.1:5001 (42)');
  hardwareState = 'loading';
  [dacCalibration, adcCalibration] = await Promise.all([
    loadDacCalibration(dacCount),
    loadAdcCalibration(dacCount),
  ]);
  hardwareState = 'ready';
  broadcastSettings();
});
