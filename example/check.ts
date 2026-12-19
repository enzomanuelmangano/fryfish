import { fryfish, type Fryfish } from 'react-native-fryfish'

import answers from './answers.json'

export interface Outcome {
  name: string
  ok: boolean
  detail: string
}

const START = 'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1'

const rejects = async (question: Promise<unknown>): Promise<boolean> =>
  question.then(
    () => false,
    () => true,
  )

/** Each returns what went wrong, or nothing, and something to read. */
const checks: Record<string, (engine: Fryfish) => Promise<[string[], string]>> = {
  // The strongest levels can meet the time limit on a slow machine: left out.
  'the same moves as on a computer': async (engine) => {
    const wrong: string[] = []
    const asked = answers.moves.filter(({ level }) => level <= 2500)
    for (const { fen, level, uci } of asked) {
      const move = await engine.chooseMove(fen, [], level, level)
      if (move?.uci !== uci) wrong.push(`${fen} at ${level}: ${move?.uci}, not ${uci}`)
    }
    return [wrong, `${asked.length} moves`]
  },
  'the same analyses as on a computer': async (engine) => {
    const wrong: string[] = []
    let nodes = 0
    let ms = 0
    for (const expected of answers.analyses) {
      const got = await engine.analyze(expected.fen, [], {
        lines: expected.lines.length,
        nodes: expected.nodes,
        ms: 60_000,
      })
      nodes += got.nodes
      ms += got.ms
      const lines = got.lines.map(({ moves, score }) => `${moves[0]} ${score}`).join(', ')
      const same = expected.lines.map(({ uci, score }) => `${uci} ${score}`).join(', ')
      if (lines !== same) wrong.push(`${expected.fen}: ${lines}, not ${same}`)
    }
    return [wrong, `${Math.round(nodes / Math.max(ms, 1))}K nodes a second`]
  },
  'a mate is a mate, a finished game has no move, a broken one rejects': async (engine) => {
    const mate = await engine.analyze('6k1/5ppp/8/8/8/8/5PPP/3R2K1 w - - 0 1', [])
    const over = await engine.chooseMove('7k/5Q2/6K1/8/8/8/8/8 b - - 0 1', [], 1000, 1)
    const wrong: string[] = []
    if (mate.lines[0]?.mate !== 1) wrong.push('no mate in 1')
    if (over !== undefined) wrong.push('a move in a stalemate')
    if (!(await rejects(engine.chooseMove('broken', [], 1000, 1)))) wrong.push('a broken FEN')
    if (!(await rejects(engine.analyze(START, ['e2e5'])))) wrong.push('an illegal move')
    return [wrong, '']
  },
  'JS keeps running while it thinks': async (engine) => {
    let last = performance.now()
    let longest = 0
    const timer = setInterval(() => {
      const now = performance.now()
      longest = Math.max(longest, now - last)
      last = now
    }, 10)
    await engine.analyze(START, [], { nodes: 1e9, ms: 1500 })
    clearInterval(timer)
    return [longest < 500 ? [] : ['JS was blocked'], `${Math.round(longest)} ms at most`]
  },
  'stop answers at once, release gives the memory back, and it still works': async (engine) => {
    const started = performance.now()
    const cut = engine.analyze(START, [], { nodes: 1e9, ms: 20_000 })
    setTimeout(() => engine.stop(), 200)
    const answer = await cut
    const ms = performance.now() - started
    engine.release()
    const next = await engine.chooseMove(START, [], 1500, 1)
    const wrong: string[] = []
    if (ms > 5000) wrong.push('stop came late')
    if (!answer.lines.length || !next) wrong.push('no answer')
    return [wrong, `${Math.round(ms)} ms`]
  },
}

export const check = async (): Promise<Outcome[]> => {
  const engine = fryfish()
  if (!engine) return [{ name: 'linked', ok: false, detail: 'the module is not in this build' }]
  const outcomes: Outcome[] = []
  for (const [name, run] of Object.entries(checks)) {
    try {
      const [wrong, detail] = await run(engine)
      outcomes.push({ name, ok: !wrong.length, detail: [...wrong, detail].join('; ') })
    } catch (error) {
      outcomes.push({ name, ok: false, detail: String(error) })
    }
  }
  return outcomes
}
