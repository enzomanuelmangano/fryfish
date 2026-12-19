// Waits for the example app to say how its checks went. Exits 0 when all passed.
import { createServer } from 'node:http'

setTimeout(() => {
  console.log('the app said nothing for 5 minutes')
  process.exit(1)
}, 300_000)

createServer(async (request, response) => {
  let body = ''
  for await (const part of request) body += part
  response.end()
  if (request.method !== 'POST') return
  const outcomes = JSON.parse(body)
  for (const { name, ok, detail } of outcomes) console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}  ${detail}`)
  process.exit(outcomes.length && outcomes.every(({ ok }) => ok) ? 0 : 1)
}).listen(8199)
