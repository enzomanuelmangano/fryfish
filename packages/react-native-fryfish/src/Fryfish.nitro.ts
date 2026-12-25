import type { HybridObject } from 'react-native-nitro-modules'

/** A move the engine chose for a level, and what it saw. */
export interface ChosenMove {
  /** UCI, e.g. `e2e4` or `e7e8q`. */
  uci: string
  /**
   * Centipawns, for the side that moves: +100 wins half of the games. The weakest
   * levels do not look ahead: theirs is what the board is worth at a glance, with
   * `depth` and `nodes` 0.
   */
  score: number
  /** Moves to a forced mate: positive when the side that moves mates. Absent otherwise. */
  mate?: number
  depth: number
  nodes: number
  ms: number
}

/**
 * Where an analysis ends at the latest: at the first of the limits it reaches.
 * It ends sooner when more of it would only say the same.
 */
export interface AnalysisLimits {
  /** How many of the best moves get a line, 1 to 10. Default 1. */
  lines?: number
  /** Positions to look at, at most. The same number gives the same answer on every phone. Default 3,000,000. */
  nodes?: number
  /** A ceiling in milliseconds, for slow phones. Default 4000. */
  ms?: number
  /**
   * For a long series nobody waits for one by one, such as a game being
   * reviewed. On iOS it works on the slow cores: the same answer in about twice
   * the time, for a quarter of the energy (measured on a Mac), until a question
   * that is not `background` comes to wait behind it. On Android it only gives
   * way to other work, on the core the system chooses. Leave room in `ms`.
   * Default false.
   */
  background?: boolean
  /**
   * Choose among these moves only, in UCI: what else was good, or what is wrong
   * with one of them. Asked right after an analysis of the same position it
   * starts from what that one learnt, and 5,000 `nodes` say as much as 20,000
   * from nothing. So its answer also depends on what was asked about the position
   * since then: the same question again can say something else. A move that is
   * not legal rejects. Default all of them, as with an empty list.
   */
  among?: string[]
  /**
   * A name for questions that belong together: each starts from what the ones
   * before it learnt, instead of from nothing. For a game being reviewed, asked
   * from its last position back to its first, half the `nodes` say as much, and
   * what a move cost is truer: the answer to it is known when the move is. For
   * a position looked at again for longer, nothing is thought twice. The same
   * questions in the same order get the same answers. Another name, or none,
   * starts from nothing, and so does the first question after a `chooseMove`.
   */
  series?: string
}

export interface AnalysisLine {
  /** The line in UCI, its first move being the one it recommends. */
  moves: string[]
  /** Centipawns, for the side that moves: +100 wins half of the games. */
  score: number
  /** Moves to a forced mate: positive when the side that moves mates. Absent otherwise. */
  mate?: number
}

export interface Analysis {
  /** Best first. Empty when the game is over. */
  lines: AnalysisLine[]
  depth: number
  nodes: number
  ms: number
}

/**
 * A chess engine on its own thread. It never blocks JS, uses no network, and
 * answers one question at a time, in order.
 *
 * A game is a starting FEN and the UCI moves played since, so repetitions count.
 * A question about a game that is not legal rejects.
 */
export interface Fryfish extends HybridObject<{ ios: 'c++'; android: 'c++' }> {
  /**
   * A move as a player of `level` (100 to 3100) makes it. The same game, level
   * and seed give the same move. Undefined when the game is over.
   */
  chooseMove(
    fen: string,
    moves: string[],
    level: number,
    seed: number
  ): Promise<ChosenMove | undefined>
  /** What the engine really thinks of the position, at full strength. */
  analyze(
    fen: string,
    moves: string[],
    limits?: AnalysisLimits
  ): Promise<Analysis>
  /**
   * Cuts short the running question and the waiting ones. Each still answers,
   * with what it has: cut short at once, that is any legal move.
   */
  stop(): void
  /** Frees the engine's memory (about 20 MB). The next question takes it back. */
  release(): void
}
