import { execFileSync } from 'node:child_process';
import { mkdirSync, readFileSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = fileURLToPath(new URL('./site/', import.meta.url));
const output = fileURLToPath(new URL('./graphics/', import.meta.url));
const font = join(output, 'FreeSans.ttf');
const fontOptions = ['-density', '96', '-font', font, '-pointsize', '20'];
const palette = { white: '#ffffff', green: '#0ac814', grey: '#808080', red: '#fa0000' };
const pages = ['index.html', 'server.html', 'commands.html', 'hardware.html',
  'webserver/webserver.html', 'webdiagnostic.html'];

mkdirSync(output, { recursive: true });
const labels = new Set();
for (const page of pages) {
  const source = readFileSync(join(root, page), 'utf8');
  for (const [, label] of source.matchAll(/imgMenu\.php\?name=([^&'"]+)/g)) {
    labels.add(decodeURIComponent(label));
  }
}

function render(text, status) {
  const metrics = execFileSync('magick', [
    ...fontOptions, 'label:' + text, '-format', '%w', 'info:',
  ], { encoding: 'utf8' });
  const width = Number(metrics) + (status ? 0 : 9);
  let height = 35;
  if (status) {
    height = Number(execFileSync('magick', [
      ...fontOptions, '-background', 'none', 'label:' + text, '-trim',
      '-format', '%h', 'info:',
    ], { encoding: 'utf8' }));
  }
  const x = status ? 1 : 5;
  const baseline = status ? height - 1 : 27;
  const name = encodeURIComponent(text);
  for (const [color, fill] of Object.entries(palette)) {
    execFileSync('magick', [
      '-size', width + 'x' + height, 'xc:black', ...fontOptions,
      '-fill', fill, '-draw', 'rectangle 1,1 ' + (width - 2) + ',' + (height - 2),
      '-fill', '#00000a', '-draw', "text " + x + ',' + baseline + " '" + text + "'",
      'PNG24:' + join(output, name + '.' + color + '.png'),
    ]);
  }
}

for (const label of labels) render(label, false);
for (const mark of ['x', 'o']) render(mark, true);
