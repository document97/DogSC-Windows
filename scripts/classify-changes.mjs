import {readFileSync} from 'node:fs';
import {fileURLToPath} from 'node:url';
import {resolve} from 'node:path';

// Only README documents qualify. LICENSE, source, workflows, and other docs do not.
export function isReadmeOnly(paths) {
  return Array.isArray(paths) && paths.length > 0 && paths.every(path =>
    typeof path === 'string' && /(?:^|\/)README(?:\.[a-z]{2}(?:-[a-z]{2})?)?(?:\.(?:md|rst|txt))?$/i.test(path));
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const paths = JSON.parse(readFileSync(process.argv[2], 'utf8'));
  process.stdout.write(isReadmeOnly(paths) ? 'readme-only' : 'code');
}
