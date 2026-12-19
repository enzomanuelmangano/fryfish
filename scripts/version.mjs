// The two packages always have the version of this repo.
import { readFileSync, writeFileSync } from 'node:fs'

const read = (path) => JSON.parse(readFileSync(path, 'utf8'))
const { version } = read('package.json')
for (const name of ['fryfish', 'react-native-fryfish']) {
  const path = `packages/${name}/package.json`
  writeFileSync(path, JSON.stringify({ ...read(path), version }, null, 2) + '\n')
}
