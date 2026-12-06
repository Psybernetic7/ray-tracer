// Copies the bundled data into public/, so the dev server serves it and the production build
// ships it: elevation for places (data/places/*.png) and elevation plus OpenStreetMap
// buildings for cities (data/cities/*.png, *.json). The repository keeps a single copy.
import { copyFileSync, mkdirSync, readdirSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const data = join(here, '..', '..', '..', 'data');
const pub = join(here, '..', 'public');

function copy(folder, extensions) {
  const source = join(data, folder);
  const target = join(pub, folder);
  mkdirSync(target, { recursive: true });
  const files = readdirSync(source).filter((name) => extensions.some((ext) => name.endsWith(ext)));
  for (const name of files) copyFileSync(join(source, name), join(target, name));
  console.log(`Copied ${files.length} files into public/${folder}/`);
}

copy('places', ['.png']);
copy('cities', ['.png', '.json']);
