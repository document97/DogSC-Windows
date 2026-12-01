import {fileURLToPath} from 'node:url';
import {resolve} from 'node:path';

export function mergeGatePasses(changeResult, readmeOnly, windowsResult) {
  if (changeResult !== 'success') return false;
  return readmeOnly === 'true' || windowsResult === 'success';
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const {CHANGE_RESULT, README_ONLY, WINDOWS_RESULT} = process.env;
  if (!mergeGatePasses(CHANGE_RESULT, README_ONLY, WINDOWS_RESULT)) {
    process.stderr.write(`Validation failed: changes=${CHANGE_RESULT}, windows=${WINDOWS_RESULT}\n`);
    process.exitCode = 1;
  } else {
    process.stdout.write(README_ONLY === 'true' ? 'README-only exemption verified.\n' : 'Windows validation passed.\n');
  }
}
